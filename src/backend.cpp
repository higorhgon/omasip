#include "backend.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QSettings>
#include <QStandardPaths>
#include <QUuid>
#include <QtMath>

#include "pjsipengine.h"

Backend::Backend(QObject *parent) : QObject(parent) {
    init(std::make_unique<PjsipEngine>(), {}, {}, nullptr, true);
}

Backend::Backend(std::unique_ptr<SipEngine> engine, const QString &dbPath, const QString &accountsPath,
                 SecretStore *secretStore, bool enableDesktopServices, QObject *parent)
    : QObject(parent) {
    init(std::move(engine), dbPath, accountsPath, secretStore, enableDesktopServices);
}

Backend::~Backend() {
    stopMicMonitor();
    if (m_testSpeakerProcess) {
        m_testSpeakerProcess->kill();
        m_testSpeakerProcess->waitForFinished(200);
    }
    if (m_engine)
        m_engine->shutdown();
}

void Backend::init(std::unique_ptr<SipEngine> engine, const QString &dbPath, const QString &accountsPath,
                   SecretStore *secretStore, bool enableDesktopServices) {
    m_persistSettings = enableDesktopServices;
    m_engine = std::move(engine);
    m_engine->setParent(this);
    m_db = std::make_unique<Database>(dbPath, this);
    m_accountStore = std::make_unique<AccountStore>(accountsPath);
    m_secretStore = secretStore ? secretStore : new SecretStore(this);

    if (enableDesktopServices) {
        QSettings settings(QStringLiteral("omasip"), QStringLiteral("omasip"));
        const QString savedClose = settings.value(QStringLiteral("window/closeAction"), QStringLiteral("tray")).toString();
        if (savedClose == QStringLiteral("tray") || savedClose == QStringLiteral("minimize")
            || savedClose == QStringLiteral("quit")) {
            m_closeAction = savedClose;
        }
        m_inputVolume = qBound(0.0, settings.value(QStringLiteral("audio/inputVolume"), 1.0).toDouble(), 1.5);
        m_outputVolume = qBound(0.0, settings.value(QStringLiteral("audio/outputVolume"), 1.0).toDouble(), 1.5);
        m_ringtoneVolume = qBound(0.0, settings.value(QStringLiteral("audio/ringtoneVolume"), 0.8).toDouble(), 1.0);
        m_noiseSuppression = qBound(0, settings.value(QStringLiteral("audio/noiseSuppression"), 50).toInt(), 100);
        m_notificationsEnabled = settings.value(QStringLiteral("notifications/enabled"), true).toBool();
        m_raiseOnIncomingCall = settings.value(QStringLiteral("notifications/raiseOnCall"), true).toBool();

        m_notifier = std::make_unique<Notifier>(this);
        connect(m_notifier.get(), &Notifier::activated, this, [this](const QString &key) {
            emit raiseWindowRequested();
            if (key.startsWith(QStringLiteral("chat:")))
                openChat(key.mid(5));
        });
        m_tray = std::make_unique<TrayIcon>(this);
        connect(m_tray.get(), &TrayIcon::activateRequested, this, &Backend::raiseWindowRequested);
        connect(m_tray.get(), &TrayIcon::quitRequested, this, &Backend::quitRequested);
        connect(m_tray.get(), &TrayIcon::availableChanged, this, &Backend::trayAvailableChanged);
        connect(m_tray.get(), &TrayIcon::statusRequested, this, [this](bool online) {
            if (m_activeAccountId.isEmpty())
                return;
            if (online)
                registerAccount(m_activeAccountId);
            else
                unregisterAccount(m_activeAccountId);
        });
        // The tray's Status submenu follows the active account.
        auto syncTrayStatus = [this] {
            m_tray->trayMenu()->setAccountStatus(!m_activeAccountId.isEmpty(), activeAccountState());
        };
        connect(this, &Backend::accountsChanged, this, syncTrayStatus);
        syncTrayStatus();
    }

    m_callTimer.setInterval(1000);
    connect(&m_callTimer, &QTimer::timeout, this, [this] {
        if (!inCall()) {
            m_callTimer.stop();
            return;
        }
        ++m_callDurationSeconds;
        emit callTimerChanged();
    });

    wireEngine();

    QString initError;
    if (!m_engine->initialize(&initError)) {
        m_engineWarning = initError;
    }

    loadAccounts();
    loadCodecPreferences();
    m_engine->setInputVolume(m_inputVolume);
    m_engine->setOutputVolume(m_outputVolume);
    m_engine->setNoiseSuppression(m_noiseSuppression);
    reloadContacts();
    reloadHistory();
    reloadConversations();

    const auto ins = m_engine->audioInputDevices();
    if (!ins.isEmpty())
        m_selectedAudioInput = ins.first().id;
    const auto outs = m_engine->audioOutputDevices();
    if (!outs.isEmpty())
        m_selectedAudioOutput = outs.first().id;
    const auto vids = m_engine->videoCaptureDevices();
    if (!vids.isEmpty())
        m_selectedVideoDevice = vids.first().id;

    updateTray();
}

void Backend::wireEngine() {
    connect(m_engine.get(), &SipEngine::registrationStateChanged, this,
            [this](const QString &accountId, const QString &state, const QString &statusText) {
                m_accountStates.insert(accountId, state);
                m_accountStatusTexts.insert(accountId, statusText);
                emit accountsChanged();
                updateTray();
            });

    connect(m_engine.get(), &SipEngine::incomingCall, this, [this](SipCallInfo call) {
        call.remoteName = resolveDisplayName(call.remoteUri, call.remoteName);
        m_calls.insert(call.callId, call);
        m_callStartTimes.insert(call.callId, QDateTime::currentSecsSinceEpoch());
        m_callConnected.insert(call.callId, false);
        m_incomingCallId = call.callId;
        emit callChanged();
        updateTray();

        if (m_notifier && m_notificationsEnabled) {
            m_notifier->notify(QStringLiteral("call:%1").arg(call.callId), tr("Incoming call"),
                               call.remoteName, true);
        }
        if (m_raiseOnIncomingCall)
            emit raiseWindowRequested();
    });

    connect(m_engine.get(), &SipEngine::callStateChanged, this, [this](SipCallInfo call) {
        call.remoteName = resolveDisplayName(call.remoteUri, call.remoteName);
        if (call.state == QStringLiteral("disconnected")) {
            const qint64 startedAt = m_callStartTimes.take(call.callId);
            const bool connected = m_callConnected.take(call.callId);
            const int duration = connected ? qMax(call.durationSeconds, m_callDurationSeconds) : 0;
            const QString status = connected
                ? QStringLiteral("answered")
                : (call.direction == QStringLiteral("incoming") ? QStringLiteral("missed") : QStringLiteral("canceled"));

            m_db->addCallRecord(call.accountId, call.remoteUri, call.remoteName, call.direction, status,
                                call.videoEnabled, duration, startedAt);
            reloadHistory();

            if (!connected && call.direction == QStringLiteral("outgoing") && !call.statusReason.isEmpty()) {
                // Map common PBX rejection codes to clean keys that QML translates
                // live (Asterisk/FreePBX often returns 403 Forbidden when the callee
                // declines or has DND enabled).
                const QString reason = call.statusReason;
                if (reason.startsWith(QStringLiteral("603 ")) || reason.startsWith(QStringLiteral("403 ")))
                    m_statusMessage = QStringLiteral("call_declined");
                else if (reason.startsWith(QStringLiteral("486 ")) || reason.startsWith(QStringLiteral("600 ")))
                    m_statusMessage = QStringLiteral("call_busy");
                else if (reason.startsWith(QStringLiteral("480 ")))
                    m_statusMessage = QStringLiteral("call_unavailable");
                else if (reason.startsWith(QStringLiteral("404 ")))
                    m_statusMessage = QStringLiteral("call_not_found");
                else if (reason.startsWith(QStringLiteral("408 ")))
                    m_statusMessage = QStringLiteral("call_timeout");
                else if (!reason.startsWith(QStringLiteral("487 "))) // 487 = we canceled it ourselves
                    m_statusMessage = reason;
                emit statusChanged();
            }

            if (m_notifier)
                m_notifier->close(QStringLiteral("call:%1").arg(call.callId));

            m_calls.remove(call.callId);
            if (m_transferOriginCallId == call.callId)
                m_transferOriginCallId = -1;
            if (m_incomingCallId == call.callId)
                m_incomingCallId = -1;
            if (m_activeCallId == call.callId) {
                if (m_transferOriginCallId >= 0 && m_calls.contains(m_transferOriginCallId)) {
                    m_activeCallId = m_transferOriginCallId;
                    m_transferOriginCallId = -1;
                } else {
                    m_activeCallId = m_calls.isEmpty() ? -1 : m_calls.constBegin().key();
                }
                m_callDurationSeconds = 0;
                if (m_activeCallId < 0)
                    m_callTimer.stop();
                emit callTimerChanged();
            }
            emit callChanged();
            updateTray();
            return;
        }

        m_calls.insert(call.callId, call);
        if (!m_callStartTimes.contains(call.callId))
            m_callStartTimes.insert(call.callId, QDateTime::currentSecsSinceEpoch());

        if (call.state == QStringLiteral("confirmed")) {
            if (!m_callConnected.value(call.callId, false)) {
                m_callConnected.insert(call.callId, true);
                m_callDurationSeconds = 0;
                m_callTimer.start();
                emit callTimerChanged();
            }
            if (m_incomingCallId == call.callId) {
                m_incomingCallId = -1;
                if (m_notifier)
                    m_notifier->close(QStringLiteral("call:%1").arg(call.callId));
            }
            m_activeCallId = call.callId;
        } else if (call.direction == QStringLiteral("outgoing") && m_activeCallId < 0) {
            m_activeCallId = call.callId;
        }

        emit callChanged();
        updateTray();
    });

    connect(m_engine.get(), &SipEngine::messageReceived, this,
            [this](const QString &accountId, const QString &fromUri, const QString &fromName, const QString &body) {
                const QString cleanUri = Database::normalizeUri(fromUri);
                const QString displayName = resolveDisplayName(cleanUri, fromName);
                m_db->addMessage(accountId, cleanUri, displayName, QStringLiteral("incoming"), body, true);
                reloadConversations();
                if (Database::normalizeUri(m_currentChatUri) == cleanUri)
                    reloadCurrentMessages();
                if (m_notifier && m_notificationsEnabled) {
                    m_notifier->notify(QStringLiteral("chat:%1").arg(cleanUri), displayName, body, false);
                }
            });

    connect(m_engine.get(), &SipEngine::messageStatusChanged, this,
            [this](const QString &, const QString &, bool delivered, const QString &reason) {
                if (!delivered && !reason.isEmpty()) {
                    m_statusMessage = reason;
                    emit statusChanged();
                }
            });

    connect(m_engine.get(), &SipEngine::devicesChanged, this, [this] {
        const auto ins = m_engine->audioInputDevices();
        if (!ins.isEmpty() && (!m_userPickedAudioInput || m_selectedAudioInput.isEmpty()))
            m_selectedAudioInput = ins.first().id;
        const auto outs = m_engine->audioOutputDevices();
        if (!outs.isEmpty() && (!m_userPickedAudioOutput || m_selectedAudioOutput.isEmpty()))
            m_selectedAudioOutput = outs.first().id;
        const auto vids = m_engine->videoCaptureDevices();
        if (!vids.isEmpty() && m_selectedVideoDevice.isEmpty())
            m_selectedVideoDevice = vids.first().id;
        emit devicesChanged();
    });

    connect(m_engine.get(), &SipEngine::engineError, this, [this](const QString &message) {
        m_statusMessage = message;
        emit statusChanged();
    });

    connect(m_engine.get(), &SipEngine::sipLogLine, this, [this](const QString &line) {
        m_sipLogLines.append(line);
        while (m_sipLogLines.size() > 300)
            m_sipLogLines.removeFirst();
        emit sipLogChanged();
    });
}

void Backend::loadAccounts() {
    m_accounts = m_accountStore->load();
    if (!m_accounts.isEmpty() && m_activeAccountId.isEmpty())
        m_activeAccountId = m_accounts.first().id;

    for (SipAccountConfig &acc : m_accounts) {
        m_accountStates.insert(acc.id, QStringLiteral("unregistered"));
        if (acc.autoRegister && acc.enabled) {
            const QString id = acc.id;
            m_secretStore->lookup(id, [this, id](const QString &password, const QString &) {
                if (SipAccountConfig *found = findAccount(id)) {
                    found->password = password;
                    if (found->autoRegister && found->enabled)
                        m_engine->registerAccount(*found);
                }
            });
        }
    }
    emit accountsChanged();
}

QString Backend::engineName() const {
    return m_engine ? m_engine->engineName() : QString();
}

bool Backend::realEngine() const {
    return m_engine && m_engine->isRealEngine();
}

QVariantList Backend::accounts() const {
    QVariantList list;
    for (const SipAccountConfig &acc : m_accounts) {
        list.append(QVariantMap{
            {QStringLiteral("id"), acc.id},
            {QStringLiteral("displayName"), acc.displayName},
            {QStringLiteral("username"), acc.username},
            {QStringLiteral("domain"), acc.domain},
            {QStringLiteral("aor"), acc.aor()},
            {QStringLiteral("transport"), acc.transport},
            {QStringLiteral("port"), acc.port},
            {QStringLiteral("outboundProxy"), acc.outboundProxy},
            {QStringLiteral("stunServer"), acc.stunServer},
            {QStringLiteral("srtp"), acc.srtp},
            {QStringLiteral("autoRegister"), acc.autoRegister},
            {QStringLiteral("enabled"), acc.enabled},
            {QStringLiteral("active"), acc.id == m_activeAccountId},
            {QStringLiteral("state"), m_accountStates.value(acc.id, QStringLiteral("unregistered"))},
            {QStringLiteral("statusText"), m_accountStatusTexts.value(acc.id)},
        });
    }
    return list;
}

QString Backend::activeAccountLabel() const {
    const SipAccountConfig *acc = findAccount(m_activeAccountId);
    if (!acc)
        return {};
    return acc->displayName.isEmpty() ? acc->aor() : QStringLiteral("%1 (%2)").arg(acc->displayName, acc->username);
}

QString Backend::activeAccountState() const {
    if (m_activeAccountId.isEmpty())
        return QStringLiteral("unregistered");
    return m_accountStates.value(m_activeAccountId, QStringLiteral("unregistered"));
}

void Backend::setDialText(const QString &text) {
    if (m_dialText == text)
        return;
    m_dialText = text;
    emit dialTextChanged();
}

QString Backend::callRemoteUri() const {
    return inCall() ? m_calls.value(m_activeCallId).remoteUri : QString();
}

QString Backend::callRemoteName() const {
    return inCall() ? m_calls.value(m_activeCallId).remoteName : QString();
}

QString Backend::callDirection() const {
    return inCall() ? m_calls.value(m_activeCallId).direction : QString();
}

QString Backend::callState() const {
    return inCall() ? m_calls.value(m_activeCallId).state : QString();
}

bool Backend::callMuted() const {
    return inCall() && m_calls.value(m_activeCallId).muted;
}

bool Backend::callOnHold() const {
    return inCall() && m_calls.value(m_activeCallId).onHold;
}

bool Backend::callVideoEnabled() const {
    return inCall() && m_calls.value(m_activeCallId).videoEnabled;
}

bool Backend::callRemoteVideoActive() const {
    return inCall() && m_calls.value(m_activeCallId).remoteVideoActive;
}

QString Backend::callDurationText() const {
    const int mins = m_callDurationSeconds / 60;
    const int secs = m_callDurationSeconds % 60;
    return QStringLiteral("%1:%2")
        .arg(mins, 2, 10, QLatin1Char('0'))
        .arg(secs, 2, 10, QLatin1Char('0'));
}

QString Backend::incomingRemoteUri() const {
    return incomingRinging() ? m_calls.value(m_incomingCallId).remoteUri : QString();
}

QString Backend::incomingRemoteName() const {
    return incomingRinging() ? m_calls.value(m_incomingCallId).remoteName : QString();
}

bool Backend::incomingVideo() const {
    return incomingRinging() && m_calls.value(m_incomingCallId).videoEnabled;
}

QVariantList Backend::activeCalls() const {
    QVariantList list;
    for (auto it = m_calls.constBegin(); it != m_calls.constEnd(); ++it) {
        const SipCallInfo &c = it.value();
        list.append(QVariantMap{
            {QStringLiteral("callId"), c.callId},
            {QStringLiteral("remoteUri"), c.remoteUri},
            {QStringLiteral("remoteName"), c.remoteName},
            {QStringLiteral("state"), c.state},
            {QStringLiteral("onHold"), c.onHold},
            {QStringLiteral("active"), c.callId == m_activeCallId},
        });
    }
    return list;
}

bool Backend::attendedTransferPending() const {
    return m_transferOriginCallId >= 0 && m_activeCallId >= 0 && m_transferOriginCallId != m_activeCallId
           && m_calls.contains(m_transferOriginCallId) && m_calls.contains(m_activeCallId);
}

QString Backend::transferOriginName() const {
    return m_calls.contains(m_transferOriginCallId) ? m_calls.value(m_transferOriginCallId).remoteName : QString();
}

void Backend::setSearchQuery(const QString &query) {
    if (m_searchQuery == query)
        return;
    m_searchQuery = query;
    emit searchQueryChanged();
    reloadContacts();
    reloadHistory();
    reloadConversations();
}

QString Backend::currentChatName() const {
    if (m_currentChatUri.isEmpty())
        return {};
    return resolveDisplayName(m_currentChatUri, m_currentChatFallbackName);
}

QVariantList Backend::audioInputDevices() const {
    QVariantList list;
    for (const SipDevice &d : m_engine->audioInputDevices())
        list.append(QVariantMap{{QStringLiteral("id"), d.id}, {QStringLiteral("name"), d.name}});
    return list;
}

QVariantList Backend::audioOutputDevices() const {
    QVariantList list;
    for (const SipDevice &d : m_engine->audioOutputDevices())
        list.append(QVariantMap{{QStringLiteral("id"), d.id}, {QStringLiteral("name"), d.name}});
    return list;
}

QVariantList Backend::videoCaptureDevices() const {
    QVariantList list;
    for (const SipDevice &d : m_engine->videoCaptureDevices())
        list.append(QVariantMap{{QStringLiteral("id"), d.id}, {QStringLiteral("name"), d.name}});
    return list;
}

QVariantList Backend::audioCodecs() const {
    QVariantList list;
    for (const SipCodec &c : m_codecs) {
        list.append(QVariantMap{
            {QStringLiteral("id"), c.id},
            {QStringLiteral("enabled"), c.enabled},
            {QStringLiteral("priority"), c.priority},
        });
    }
    return list;
}

void Backend::clearStatusMessage() {
    if (m_statusMessage.isEmpty())
        return;
    m_statusMessage.clear();
    emit statusChanged();
}

void Backend::appendDigit(const QString &digit) {
    if (digit.isEmpty())
        return;
    if (inCall() && callState() == QStringLiteral("confirmed")) {
        sendDtmf(digit);
        return;
    }
    setDialText(m_dialText + digit);
}

void Backend::backspaceDial() {
    if (!m_dialText.isEmpty())
        setDialText(m_dialText.left(m_dialText.size() - 1));
}

void Backend::dial(const QString &target, bool withVideo) {
    const QString raw = target.trimmed().isEmpty() ? m_dialText.trimmed() : target.trimmed();
    if (raw.isEmpty())
        return;

    const QString uri = resolveTargetUri(raw);
    clearStatusMessage();
    const int id = m_engine->makeCall(m_activeAccountId, uri, withVideo);
    if (id < 0) {
        if (m_statusMessage.isEmpty())
            m_statusMessage = m_engineWarning.isEmpty() ? QStringLiteral("Call failed") : m_engineWarning;
        emit statusChanged();
        return;
    }
    m_activeCallId = id;
    emit callChanged();
}

void Backend::answerIncoming(bool withVideo) {
    if (!incomingRinging())
        return;
    const int id = m_incomingCallId;
    m_engine->answerCall(id, withVideo);
}

void Backend::declineIncoming() {
    if (!incomingRinging())
        return;
    m_engine->hangupCall(m_incomingCallId);
}

void Backend::hangup(int specificCallId) {
    const int id = specificCallId >= 0 ? specificCallId : m_activeCallId;
    if (id < 0)
        return;
    m_engine->hangupCall(id);
}

void Backend::toggleMute() {
    if (!inCall())
        return;
    m_engine->setMuted(m_activeCallId, !callMuted());
}

void Backend::toggleHold() {
    if (!inCall())
        return;
    m_engine->setHold(m_activeCallId, !callOnHold());
}

void Backend::toggleVideo() {
    if (!inCall())
        return;
    m_engine->setVideoEnabled(m_activeCallId, !callVideoEnabled());
}

void Backend::sendDtmf(const QString &digits) {
    if (!inCall() || digits.isEmpty())
        return;
    m_engine->sendDtmf(m_activeCallId, digits);
}

void Backend::blindTransfer(const QString &target) {
    if (!inCall() || target.trimmed().isEmpty())
        return;
    m_engine->blindTransfer(m_activeCallId, resolveTargetUri(target.trimmed()));
}

void Backend::attendedTransfer(int targetCallId) {
    if (!inCall() || targetCallId < 0 || targetCallId == m_activeCallId)
        return;
    m_engine->attendedTransfer(m_activeCallId, targetCallId);
}

void Backend::startAttendedTransfer(const QString &target) {
    const QString clean = target.trimmed();
    if (!inCall() || clean.isEmpty())
        return;
    const int originId = m_activeCallId;
    if (!callOnHold())
        m_engine->setHold(originId, true);
    m_transferOriginCallId = originId;

    const QString uri = resolveTargetUri(clean);
    clearStatusMessage();
    const int consultId = m_engine->makeCall(m_activeAccountId, uri, false);
    if (consultId < 0) {
        m_transferOriginCallId = -1;
        if (m_statusMessage.isEmpty())
            m_statusMessage = m_engineWarning.isEmpty() ? QStringLiteral("Call failed") : m_engineWarning;
        emit statusChanged();
        return;
    }
    m_activeCallId = consultId;
    emit callChanged();
}

void Backend::completeAttendedTransfer() {
    if (!attendedTransferPending())
        return;
    const int originId = m_transferOriginCallId;
    const int consultId = m_activeCallId;
    m_transferOriginCallId = -1;
    m_engine->attendedTransfer(originId, consultId);
    emit callChanged();
}

void Backend::cancelAttendedTransfer() {
    if (!attendedTransferPending())
        return;
    const int originId = m_transferOriginCallId;
    const int consultId = m_activeCallId;
    m_transferOriginCallId = -1;
    m_engine->hangupCall(consultId);
    m_activeCallId = originId;
    m_engine->setHold(originId, false);
    emit callChanged();
}

void Backend::switchActiveCall(int callId) {
    if (!m_calls.contains(callId))
        return;
    m_activeCallId = callId;
    emit callChanged();
}

QString Backend::saveAccount(const QString &id, const QString &displayName, const QString &username,
                             const QString &domain, const QString &password, const QString &transport, int port,
                             const QString &outboundProxy, const QString &stunServer, const QString &srtp,
                             bool autoRegister) {
    if (username.trimmed().isEmpty() || domain.trimmed().isEmpty())
        return {};

    const QString accountId = id.trimmed().isEmpty() ? QUuid::createUuid().toString(QUuid::WithoutBraces) : id.trimmed();
    SipAccountConfig *existing = findAccount(accountId);
    SipAccountConfig cfg = existing ? *existing : SipAccountConfig{};
    cfg.id = accountId;
    cfg.displayName = displayName.trimmed();
    cfg.username = username.trimmed();
    cfg.domain = domain.trimmed();
    if (!password.isEmpty())
        cfg.password = password;
    cfg.transport = transport.isEmpty() ? QStringLiteral("udp") : transport.toLower();
    cfg.port = port > 0 ? port : (cfg.transport == QStringLiteral("tls") ? 5061 : 5060);
    cfg.outboundProxy = outboundProxy.trimmed();
    cfg.stunServer = stunServer.trimmed();
    cfg.srtp = srtp.isEmpty() ? QStringLiteral("optional") : srtp.toLower();
    cfg.autoRegister = autoRegister;
    cfg.enabled = true;

    if (existing)
        *existing = cfg;
    else
        m_accounts.append(cfg);

    if (m_activeAccountId.isEmpty())
        m_activeAccountId = accountId;

    QString saveError;
    if (!m_accountStore->save(m_accounts, &saveError)) {
        m_statusMessage = saveError;
        emit statusChanged();
    }

    if (!password.isEmpty()) {
        m_secretStore->store(accountId, password, [this](const QString &err) {
            if (!err.isEmpty()) {
                m_statusMessage = err;
                emit statusChanged();
            }
        });
    }

    if (cfg.autoRegister)
        m_engine->registerAccount(cfg);

    emit accountsChanged();
    return accountId;
}

void Backend::deleteAccount(const QString &id) {
    m_engine->unregisterAccount(id);
    for (int i = 0; i < m_accounts.size(); ++i) {
        if (m_accounts[i].id == id) {
            m_accounts.removeAt(i);
            break;
        }
    }
    m_accountStates.remove(id);
    m_accountStatusTexts.remove(id);
    m_secretStore->clear(id, [](const QString &) {});
    if (m_activeAccountId == id)
        m_activeAccountId = m_accounts.isEmpty() ? QString() : m_accounts.first().id;

    m_accountStore->save(m_accounts);
    emit accountsChanged();
    updateTray();
}

void Backend::setActiveAccount(const QString &id) {
    if (m_activeAccountId == id || !findAccount(id))
        return;
    m_activeAccountId = id;
    emit accountsChanged();
}

void Backend::registerAccount(const QString &id) {
    SipAccountConfig *acc = findAccount(id);
    if (!acc)
        return;
    if (!acc->password.isEmpty()) {
        m_engine->registerAccount(*acc);
        return;
    }
    m_secretStore->lookup(id, [this, id](const QString &password, const QString &) {
        if (SipAccountConfig *found = findAccount(id)) {
            found->password = password;
            m_engine->registerAccount(*found);
        }
    });
}

void Backend::unregisterAccount(const QString &id) {
    m_engine->unregisterAccount(id);
}

int Backend::saveContact(int id, const QString &name, const QString &uri, const QString &extension,
                         const QString &notes, bool favorite) {
    const int saved = m_db->upsertContact(name, resolveTargetUri(uri), extension, notes, favorite, id);
    if (saved > 0) {
        reloadContacts();
        reloadHistory();
        reloadConversations();
        emit currentChatChanged();
    }
    return saved;
}

void Backend::deleteContact(int id) {
    if (m_db->deleteContact(id)) {
        reloadContacts();
        reloadHistory();
        reloadConversations();
    }
}

void Backend::clearCallHistory() {
    if (m_db->clearCallHistory())
        reloadHistory();
}

void Backend::openChat(const QString &peerUri, const QString &peerName) {
    const QString clean = resolveTargetUri(peerUri);
    if (clean.isEmpty())
        return;
    m_currentChatUri = clean;
    m_currentChatFallbackName = peerName;
    emit currentChatChanged();
    reloadCurrentMessages();
}

void Backend::sendChatMessage(const QString &body) {
    const QString text = body.trimmed();
    if (text.isEmpty() || m_currentChatUri.isEmpty())
        return;
    m_engine->sendMessage(m_activeAccountId, m_currentChatUri, text);
    m_db->addMessage(m_activeAccountId, m_currentChatUri, currentChatName(), QStringLiteral("outgoing"), text, true);
    reloadConversations();
    reloadCurrentMessages();
}

void Backend::clearConversation(const QString &peerUri) {
    const QString clean = Database::normalizeUri(peerUri);
    if (m_db->clearConversation(clean)) {
        reloadConversations();
        if (Database::normalizeUri(m_currentChatUri) == clean)
            reloadCurrentMessages();
    }
}

void Backend::setAudioInput(const QString &deviceId) {
    m_userPickedAudioInput = true;
    m_selectedAudioInput = deviceId;
    m_engine->setAudioInputDevice(deviceId);
    if (m_micProcess)
        startMicMonitor();
    emit devicesChanged();
}

void Backend::setAudioOutput(const QString &deviceId) {
    m_userPickedAudioOutput = true;
    m_selectedAudioOutput = deviceId;
    m_engine->setAudioOutputDevice(deviceId);
    emit devicesChanged();
}

void Backend::setVideoDevice(const QString &deviceId) {
    m_selectedVideoDevice = deviceId;
    m_engine->setVideoCaptureDevice(deviceId);
    emit devicesChanged();
}

void Backend::refreshDevices() {
    m_engine->refreshDevices();
    emit devicesChanged();
}

void Backend::toggleCodec(const QString &codecId, bool enabled) {
    for (SipCodec &c : m_codecs) {
        if (c.id == codecId) {
            c.enabled = enabled;
            break;
        }
    }
    applyCodecOrder();
    saveCodecPreferences();
    emit codecsChanged();
}

void Backend::moveCodec(const QString &codecId, int delta) {
    int idx = -1;
    for (int i = 0; i < m_codecs.size(); ++i) {
        if (m_codecs[i].id == codecId) {
            idx = i;
            break;
        }
    }
    const int next = idx + delta;
    if (idx < 0 || next < 0 || next >= m_codecs.size())
        return;
    m_codecs.move(idx, next);
    applyCodecOrder();
    saveCodecPreferences();
    emit codecsChanged();
}

void Backend::clearSipLog() {
    if (m_sipLogLines.isEmpty())
        return;
    m_sipLogLines.clear();
    emit sipLogChanged();
}

void Backend::setCloseAction(const QString &action) {
    if (action != QStringLiteral("tray") && action != QStringLiteral("minimize") && action != QStringLiteral("quit"))
        return;
    if (m_closeAction == action)
        return;
    m_closeAction = action;
    if (m_persistSettings) {
        QSettings settings(QStringLiteral("omasip"), QStringLiteral("omasip"));
        settings.setValue(QStringLiteral("window/closeAction"), m_closeAction);
    }
    emit closeActionChanged();
}

void Backend::setNotificationsEnabled(bool enabled) {
    if (m_notificationsEnabled == enabled)
        return;
    m_notificationsEnabled = enabled;
    if (m_persistSettings) {
        QSettings settings(QStringLiteral("omasip"), QStringLiteral("omasip"));
        settings.setValue(QStringLiteral("notifications/enabled"), m_notificationsEnabled);
    }
    emit preferencesChanged();
}

void Backend::setRaiseOnIncomingCall(bool enabled) {
    if (m_raiseOnIncomingCall == enabled)
        return;
    m_raiseOnIncomingCall = enabled;
    if (m_persistSettings) {
        QSettings settings(QStringLiteral("omasip"), QStringLiteral("omasip"));
        settings.setValue(QStringLiteral("notifications/raiseOnCall"), m_raiseOnIncomingCall);
    }
    emit preferencesChanged();
}

QString Backend::appVersion() const {
    const QString v = QCoreApplication::applicationVersion();
    return v.isEmpty() ? QStringLiteral("0.1.0") : v;
}

void Backend::setInputVolume(double volume) {
    const double clamped = qBound(0.0, volume, 1.5);
    if (qFuzzyCompare(m_inputVolume, clamped))
        return;
    m_inputVolume = clamped;
    m_engine->setInputVolume(m_inputVolume);
    if (m_persistSettings) {
        QSettings settings(QStringLiteral("omasip"), QStringLiteral("omasip"));
        settings.setValue(QStringLiteral("audio/inputVolume"), m_inputVolume);
    }
    emit audioSettingsChanged();
}

void Backend::setOutputVolume(double volume) {
    const double clamped = qBound(0.0, volume, 1.5);
    if (qFuzzyCompare(m_outputVolume, clamped))
        return;
    m_outputVolume = clamped;
    m_engine->setOutputVolume(m_outputVolume);
    if (m_persistSettings) {
        QSettings settings(QStringLiteral("omasip"), QStringLiteral("omasip"));
        settings.setValue(QStringLiteral("audio/outputVolume"), m_outputVolume);
    }
    emit audioSettingsChanged();
}

void Backend::setRingtoneVolume(double volume) {
    const double clamped = qBound(0.0, volume, 1.0);
    if (qFuzzyCompare(m_ringtoneVolume, clamped))
        return;
    m_ringtoneVolume = clamped;
    if (m_persistSettings) {
        QSettings settings(QStringLiteral("omasip"), QStringLiteral("omasip"));
        settings.setValue(QStringLiteral("audio/ringtoneVolume"), m_ringtoneVolume);
    }
    emit audioSettingsChanged();
}

void Backend::setNoiseSuppression(int percent) {
    const int clamped = qBound(0, percent, 100);
    if (m_noiseSuppression == clamped)
        return;
    m_noiseSuppression = clamped;
    m_engine->setNoiseSuppression(m_noiseSuppression);
    if (m_persistSettings) {
        QSettings settings(QStringLiteral("omasip"), QStringLiteral("omasip"));
        settings.setValue(QStringLiteral("audio/noiseSuppression"), m_noiseSuppression);
    }
    emit audioSettingsChanged();
}

void Backend::startMicMonitor() {
    stopMicMonitor();
    if (!m_persistSettings)
        return;
    const QString parec = QStandardPaths::findExecutable(QStringLiteral("parec"));
    if (parec.isEmpty())
        return;

    m_micProcess = new QProcess(this);
    connect(m_micProcess, &QProcess::readyReadStandardOutput, this, [this] {
        if (!m_micProcess)
            return;
        const QByteArray pcm = m_micProcess->readAllStandardOutput();
        const qsizetype samples = pcm.size() / 2;
        if (samples <= 0)
            return;
        const auto *data = reinterpret_cast<const qint16 *>(pcm.constData());
        double sumSq = 0.0;
        for (qsizetype i = 0; i < samples; ++i) {
            const double s = static_cast<double>(data[i]) / 32768.0;
            sumSq += s * s;
        }
        const double rms = qSqrt(sumSq / static_cast<double>(samples));
        // Boost and smooth so normal speaking voice fills the 3-bar meter nicely.
        const double scaled = qBound(0.0, rms * 5.5 * m_inputVolume, 1.0);
        m_micLevel = m_micLevel * 0.45 + scaled * 0.55;
        emit micLevelChanged();
    });
    connect(m_micProcess, &QProcess::finished, this, [this] {
        if (m_micProcess) {
            m_micProcess->deleteLater();
            m_micProcess = nullptr;
        }
        if (m_micLevel > 0.0) {
            m_micLevel = 0.0;
            emit micLevelChanged();
        }
    });

    QStringList args{QStringLiteral("--format=s16le"), QStringLiteral("--channels=1"),
                     QStringLiteral("--rate=16000"), QStringLiteral("--latency-msec=40")};
    if (!m_selectedAudioInput.isEmpty() && !m_selectedAudioInput.at(0).isDigit())
        args << QStringLiteral("-d") << m_selectedAudioInput;
    m_micProcess->start(parec, args);
}

void Backend::stopMicMonitor() {
    if (m_micProcess) {
        m_micProcess->disconnect(this);
        m_micProcess->kill();
        m_micProcess->deleteLater();
        m_micProcess = nullptr;
    }
    if (m_micLevel > 0.0) {
        m_micLevel = 0.0;
        emit micLevelChanged();
    }
}

void Backend::testSpeaker() {
    if (m_testSpeakerProcess) {
        m_testSpeakerProcess->kill();
        m_testSpeakerProcess->deleteLater();
        m_testSpeakerProcess = nullptr;
    }
    const QString paplay = QStandardPaths::findExecutable(QStringLiteral("paplay"));
    if (paplay.isEmpty())
        return;

    // Synthesize a stereo left -> right -> both chime (44.1kHz stereo 16-bit PCM)
    // so headphones and speakers are verified on each channel independently.
    constexpr int sampleRate = 44100;
    struct Segment {
        double freq;
        int ms;
        double leftGain;
        double rightGain;
    };
    constexpr Segment segments[] = {
        {523.25, 320, 1.0, 0.0}, // Left channel (C5)
        {0.0,    80,  0.0, 0.0}, // Brief gap
        {659.25, 320, 0.0, 1.0}, // Right channel (E5)
        {0.0,    80,  0.0, 0.0}, // Brief gap
        {783.99, 340, 0.85, 0.85}, // Both channels (G5)
    };

    int totalFrames = 0;
    for (const Segment &seg : segments)
        totalFrames += (sampleRate * seg.ms) / 1000;

    QByteArray pcm(totalFrames * 2 * static_cast<int>(sizeof(qint16)), Qt::Uninitialized);
    auto *out = reinterpret_cast<qint16 *>(pcm.data());
    const double masterGain = qBound(0.05, m_outputVolume * 0.35, 0.75);

    int frameOffset = 0;
    for (const Segment &seg : segments) {
        const int frames = (sampleRate * seg.ms) / 1000;
        for (int i = 0; i < frames; ++i) {
            double wave = 0.0;
            if (seg.freq > 0.0) {
                const double t = static_cast<double>(i) / sampleRate;
                const double env = qMin(1.0, i / 400.0) * qMin(1.0, (frames - i) / 2200.0);
                wave = qSin(2.0 * M_PI * seg.freq * t) * env * masterGain;
            }
            const int idx = (frameOffset + i) * 2;
            out[idx] = static_cast<qint16>(qBound(-32767.0, wave * seg.leftGain * 32767.0, 32767.0));
            out[idx + 1] = static_cast<qint16>(qBound(-32767.0, wave * seg.rightGain * 32767.0, 32767.0));
        }
        frameOffset += frames;
    }

    m_testSpeakerProcess = new QProcess(this);
    m_speakerTesting = true;
    emit speakerTestingChanged();

    connect(m_testSpeakerProcess, &QProcess::finished, this, [this] {
        if (m_testSpeakerProcess) {
            m_testSpeakerProcess->deleteLater();
            m_testSpeakerProcess = nullptr;
        }
        m_speakerTesting = false;
        emit speakerTestingChanged();
    });

    QStringList args{QStringLiteral("--raw"), QStringLiteral("--format=s16le"),
                     QStringLiteral("--channels=2"), QStringLiteral("--rate=44100")};
    if (!m_selectedAudioOutput.isEmpty() && !m_selectedAudioOutput.at(0).isDigit())
        args << QStringLiteral("--device=") + m_selectedAudioOutput;
    m_testSpeakerProcess->start(paplay, args);
    m_testSpeakerProcess->write(pcm);
    m_testSpeakerProcess->closeWriteChannel();
}

void Backend::loadCodecPreferences() {
    QList<SipCodec> available = m_engine->audioCodecs();
    if (available.isEmpty())
        return;

    // Default sort: enabled codecs by descending priority, then disabled alphabetically.
    std::stable_sort(available.begin(), available.end(), [](const SipCodec &a, const SipCodec &b) {
        if (a.enabled != b.enabled)
            return a.enabled;
        if (a.priority != b.priority)
            return a.priority > b.priority;
        return a.id.compare(b.id, Qt::CaseInsensitive) < 0;
    });

    if (m_persistSettings) {
        QSettings settings(QStringLiteral("omasip"), QStringLiteral("omasip"));
        const QStringList savedOrder = settings.value(QStringLiteral("codecs/order")).toStringList();
        const QStringList savedEnabled = settings.value(QStringLiteral("codecs/enabled")).toStringList();
        if (!savedOrder.isEmpty()) {
            QHash<QString, SipCodec> byId;
            for (const SipCodec &c : available)
                byId.insert(c.id, c);

            QList<SipCodec> ordered;
            const QSet<QString> enabledSet(savedEnabled.begin(), savedEnabled.end());
            for (const QString &id : savedOrder) {
                if (byId.contains(id)) {
                    SipCodec c = byId.take(id);
                    c.enabled = enabledSet.contains(id);
                    ordered.append(c);
                }
            }
            for (const SipCodec &rest : available) {
                if (byId.contains(rest.id)) {
                    SipCodec c = rest;
                    c.enabled = enabledSet.contains(c.id);
                    ordered.append(c);
                }
            }
            available = ordered;
        }
    }

    m_codecs = available;
    applyCodecOrder();
    emit codecsChanged();
}

void Backend::applyCodecOrder() {
    int prio = 230;
    for (SipCodec &c : m_codecs) {
        c.priority = c.enabled ? qMax(1, prio--) : 0;
        m_engine->setCodecPriority(c.id, c.priority);
    }
}

void Backend::saveCodecPreferences() {
    if (!m_persistSettings)
        return;
    QStringList order;
    QStringList enabled;
    for (const SipCodec &c : m_codecs) {
        order.append(c.id);
        if (c.enabled)
            enabled.append(c.id);
    }
    QSettings settings(QStringLiteral("omasip"), QStringLiteral("omasip"));
    settings.setValue(QStringLiteral("codecs/order"), order);
    settings.setValue(QStringLiteral("codecs/enabled"), enabled);
}

void Backend::reloadContacts() {
    m_contacts = m_db->contacts(m_searchQuery);
    emit contactsChanged();
}

void Backend::reloadHistory() {
    m_callHistory = m_db->callHistory(m_searchQuery);
    emit historyChanged();
}

void Backend::reloadConversations() {
    m_conversations = m_db->conversations(m_searchQuery);
    emit messagesChanged();
}

void Backend::reloadCurrentMessages() {
    m_currentMessages = m_currentChatUri.isEmpty() ? QVariantList() : m_db->messagesForPeer(m_currentChatUri);
    emit messagesChanged();
}

void Backend::retranslateTray() {
    if (m_tray)
        m_tray->trayMenu()->refresh();
}

void Backend::updateTray() {
    if (!m_tray)
        return;
    if (incomingRinging()) {
        m_tray->setStatusText(QStringLiteral("NeedsAttention"),
                              QStringLiteral("Omasip — %1").arg(incomingRemoteName()));
    } else if (inCall()) {
        m_tray->setStatusText(QStringLiteral("Active"),
                              QStringLiteral("Omasip — %1").arg(callRemoteName()));
    } else {
        m_tray->setStatusText(QStringLiteral("Active"), QStringLiteral("Omasip"));
    }
}

QString Backend::resolveTargetUri(const QString &target) const {
    const QString clean = Database::normalizeUri(target);
    if (clean.isEmpty())
        return {};
    if (clean.startsWith(QStringLiteral("sip:"), Qt::CaseInsensitive)
        || clean.startsWith(QStringLiteral("sips:"), Qt::CaseInsensitive)) {
        return clean;
    }
    if (clean.contains('@'))
        return QStringLiteral("sip:%1").arg(clean);
    if (const SipAccountConfig *acc = findAccount(m_activeAccountId); acc && !acc->domain.isEmpty()) {
        QString uri = QStringLiteral("sip:%1@%2").arg(clean, acc->domain);
        if (acc->port > 0 && acc->port != 5060)
            uri += QStringLiteral(":%1").arg(acc->port);
        if (acc->transport == QStringLiteral("tcp"))
            uri += QStringLiteral(";transport=tcp");
        else if (acc->transport == QStringLiteral("tls"))
            uri += QStringLiteral(";transport=tls");
        return uri;
    }
    return clean;
}

QString Backend::resolveDisplayName(const QString &uri, const QString &fallback) const {
    const QString fromDb = m_db->contactNameForUri(uri);
    if (!fromDb.isEmpty())
        return fromDb;
    if (!fallback.trimmed().isEmpty())
        return fallback.trimmed();
    return Database::normalizeUri(uri);
}

const SipAccountConfig *Backend::findAccount(const QString &id) const {
    for (const SipAccountConfig &acc : m_accounts) {
        if (acc.id == id)
            return &acc;
    }
    return nullptr;
}

SipAccountConfig *Backend::findAccount(const QString &id) {
    for (SipAccountConfig &acc : m_accounts) {
        if (acc.id == id)
            return &acc;
    }
    return nullptr;
}
