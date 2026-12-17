#pragma once

#include <QHash>
#include <QObject>
#include <QProcess>
#include <QTimer>
#include <QVariantList>
#include <memory>

#include "accountstore.h"
#include "database.h"
#include "notifier.h"
#include "secretstore.h"
#include "sipengine.h"
#include "tray.h"

// Owns all SIP state, call lifecycle, accounts, contacts, call history,
// SIP SIMPLE messages, and audio/video device selection.
class Backend : public QObject {
    Q_OBJECT

    Q_PROPERTY(QString engineName READ engineName CONSTANT)
    Q_PROPERTY(bool realEngine READ realEngine CONSTANT)
    Q_PROPERTY(QString engineWarning READ engineWarning NOTIFY statusChanged)
    Q_PROPERTY(QString statusMessage READ statusMessage NOTIFY statusChanged)

    Q_PROPERTY(QVariantList accounts READ accounts NOTIFY accountsChanged)
    Q_PROPERTY(QString activeAccountId READ activeAccountId NOTIFY accountsChanged)
    Q_PROPERTY(QString activeAccountLabel READ activeAccountLabel NOTIFY accountsChanged)
    Q_PROPERTY(QString activeAccountState READ activeAccountState NOTIFY accountsChanged)

    Q_PROPERTY(QString dialText READ dialText WRITE setDialText NOTIFY dialTextChanged)

    Q_PROPERTY(bool inCall READ inCall NOTIFY callChanged)
    Q_PROPERTY(bool incomingRinging READ incomingRinging NOTIFY callChanged)
    Q_PROPERTY(int callId READ callId NOTIFY callChanged)
    Q_PROPERTY(QString callRemoteUri READ callRemoteUri NOTIFY callChanged)
    Q_PROPERTY(QString callRemoteName READ callRemoteName NOTIFY callChanged)
    Q_PROPERTY(QString callDirection READ callDirection NOTIFY callChanged)
    Q_PROPERTY(QString callState READ callState NOTIFY callChanged)
    Q_PROPERTY(bool callMuted READ callMuted NOTIFY callChanged)
    Q_PROPERTY(bool callOnHold READ callOnHold NOTIFY callChanged)
    Q_PROPERTY(bool callVideoEnabled READ callVideoEnabled NOTIFY callChanged)
    Q_PROPERTY(bool callRemoteVideoActive READ callRemoteVideoActive NOTIFY callChanged)
    Q_PROPERTY(int callDurationSeconds READ callDurationSeconds NOTIFY callTimerChanged)
    Q_PROPERTY(QString callDurationText READ callDurationText NOTIFY callTimerChanged)

    Q_PROPERTY(int incomingCallId READ incomingCallId NOTIFY callChanged)
    Q_PROPERTY(QString incomingRemoteUri READ incomingRemoteUri NOTIFY callChanged)
    Q_PROPERTY(QString incomingRemoteName READ incomingRemoteName NOTIFY callChanged)
    Q_PROPERTY(bool incomingVideo READ incomingVideo NOTIFY callChanged)
    Q_PROPERTY(QVariantList activeCalls READ activeCalls NOTIFY callChanged)
    Q_PROPERTY(bool attendedTransferPending READ attendedTransferPending NOTIFY callChanged)
    Q_PROPERTY(QString transferOriginName READ transferOriginName NOTIFY callChanged)

    Q_PROPERTY(QString searchQuery READ searchQuery WRITE setSearchQuery NOTIFY searchQueryChanged)
    Q_PROPERTY(QVariantList contacts READ contacts NOTIFY contactsChanged)
    Q_PROPERTY(QVariantList callHistory READ callHistory NOTIFY historyChanged)
    Q_PROPERTY(QVariantList conversations READ conversations NOTIFY messagesChanged)

    Q_PROPERTY(QString currentChatUri READ currentChatUri NOTIFY currentChatChanged)
    Q_PROPERTY(QString currentChatName READ currentChatName NOTIFY currentChatChanged)
    Q_PROPERTY(QVariantList currentMessages READ currentMessages NOTIFY messagesChanged)

    Q_PROPERTY(QVariantList audioInputDevices READ audioInputDevices NOTIFY devicesChanged)
    Q_PROPERTY(QVariantList audioOutputDevices READ audioOutputDevices NOTIFY devicesChanged)
    Q_PROPERTY(QVariantList videoCaptureDevices READ videoCaptureDevices NOTIFY devicesChanged)
    Q_PROPERTY(QString selectedAudioInput READ selectedAudioInput NOTIFY devicesChanged)
    Q_PROPERTY(QString selectedAudioOutput READ selectedAudioOutput NOTIFY devicesChanged)
    Q_PROPERTY(QString selectedVideoDevice READ selectedVideoDevice NOTIFY devicesChanged)
    Q_PROPERTY(QVariantList audioCodecs READ audioCodecs NOTIFY codecsChanged)
    Q_PROPERTY(QString sipLog READ sipLog NOTIFY sipLogChanged)
    Q_PROPERTY(QString closeAction READ closeAction WRITE setCloseAction NOTIFY closeActionChanged)
    Q_PROPERTY(bool notificationsEnabled READ notificationsEnabled WRITE setNotificationsEnabled NOTIFY preferencesChanged)
    Q_PROPERTY(bool raiseOnIncomingCall READ raiseOnIncomingCall WRITE setRaiseOnIncomingCall NOTIFY preferencesChanged)
    Q_PROPERTY(QString appVersion READ appVersion CONSTANT)
    Q_PROPERTY(bool trayAvailable READ trayAvailable NOTIFY trayAvailableChanged)
    Q_PROPERTY(double inputVolume READ inputVolume WRITE setInputVolume NOTIFY audioSettingsChanged)
    Q_PROPERTY(double outputVolume READ outputVolume WRITE setOutputVolume NOTIFY audioSettingsChanged)
    Q_PROPERTY(double ringtoneVolume READ ringtoneVolume WRITE setRingtoneVolume NOTIFY audioSettingsChanged)
    Q_PROPERTY(int noiseSuppression READ noiseSuppression WRITE setNoiseSuppression NOTIFY audioSettingsChanged)
    Q_PROPERTY(double micLevel READ micLevel NOTIFY micLevelChanged)
    Q_PROPERTY(bool speakerTesting READ speakerTesting NOTIFY speakerTestingChanged)

public:
    explicit Backend(QObject *parent = nullptr);
    Backend(std::unique_ptr<SipEngine> engine, const QString &dbPath, const QString &accountsPath,
            SecretStore *secretStore = nullptr, bool enableDesktopServices = false, QObject *parent = nullptr);
    ~Backend() override;

    QString engineName() const;
    bool realEngine() const;
    QString engineWarning() const { return m_engineWarning; }
    QString statusMessage() const { return m_statusMessage; }

    QVariantList accounts() const;
    QString activeAccountId() const { return m_activeAccountId; }
    QString activeAccountLabel() const;
    QString activeAccountState() const;

    QString dialText() const { return m_dialText; }
    void setDialText(const QString &text);

    bool inCall() const { return m_activeCallId >= 0 && m_calls.contains(m_activeCallId); }
    bool incomingRinging() const { return m_incomingCallId >= 0 && m_calls.contains(m_incomingCallId); }
    int callId() const { return m_activeCallId; }
    QString callRemoteUri() const;
    QString callRemoteName() const;
    QString callDirection() const;
    QString callState() const;
    bool callMuted() const;
    bool callOnHold() const;
    bool callVideoEnabled() const;
    bool callRemoteVideoActive() const;
    int callDurationSeconds() const { return m_callDurationSeconds; }
    QString callDurationText() const;

    int incomingCallId() const { return m_incomingCallId; }
    QString incomingRemoteUri() const;
    QString incomingRemoteName() const;
    bool incomingVideo() const;
    QVariantList activeCalls() const;
    bool attendedTransferPending() const;
    QString transferOriginName() const;

    QString searchQuery() const { return m_searchQuery; }
    void setSearchQuery(const QString &query);
    QVariantList contacts() const { return m_contacts; }
    QVariantList callHistory() const { return m_callHistory; }
    QVariantList conversations() const { return m_conversations; }

    QString currentChatUri() const { return m_currentChatUri; }
    QString currentChatName() const;
    QVariantList currentMessages() const { return m_currentMessages; }

    QVariantList audioInputDevices() const;
    QVariantList audioOutputDevices() const;
    QVariantList videoCaptureDevices() const;
    QString selectedAudioInput() const { return m_selectedAudioInput; }
    QString selectedAudioOutput() const { return m_selectedAudioOutput; }
    QString selectedVideoDevice() const { return m_selectedVideoDevice; }
    QVariantList audioCodecs() const;
    QString sipLog() const { return m_sipLogLines.join(QLatin1Char('\n')); }
    QString closeAction() const { return m_closeAction; }
    void setCloseAction(const QString &action);
    bool notificationsEnabled() const { return m_notificationsEnabled; }
    void setNotificationsEnabled(bool enabled);
    bool raiseOnIncomingCall() const { return m_raiseOnIncomingCall; }
    void setRaiseOnIncomingCall(bool enabled);
    QString appVersion() const;
    // A tray host shows the item, so closing the window can hide it there.
    bool trayAvailable() const { return m_tray && m_tray->available(); }
    // The language changed, so the tray menu labels did too.
    void retranslateTray();
    double inputVolume() const { return m_inputVolume; }
    void setInputVolume(double volume);
    double outputVolume() const { return m_outputVolume; }
    void setOutputVolume(double volume);
    double ringtoneVolume() const { return m_ringtoneVolume; }
    void setRingtoneVolume(double volume);
    int noiseSuppression() const { return m_noiseSuppression; }
    void setNoiseSuppression(int percent);
    double micLevel() const { return m_micLevel; }
    bool speakerTesting() const { return m_speakerTesting; }

    // Dialing & active call actions
    Q_INVOKABLE void clearStatusMessage();
    Q_INVOKABLE void appendDigit(const QString &digit);
    Q_INVOKABLE void backspaceDial();
    Q_INVOKABLE void dial(const QString &target = {}, bool withVideo = false);
    Q_INVOKABLE void answerIncoming(bool withVideo = false);
    Q_INVOKABLE void declineIncoming();
    Q_INVOKABLE void hangup(int specificCallId = -1);
    Q_INVOKABLE void toggleMute();
    Q_INVOKABLE void toggleHold();
    Q_INVOKABLE void toggleVideo();
    Q_INVOKABLE void sendDtmf(const QString &digits);
    Q_INVOKABLE void blindTransfer(const QString &target);
    Q_INVOKABLE void attendedTransfer(int targetCallId);
    Q_INVOKABLE void startAttendedTransfer(const QString &target);
    Q_INVOKABLE void completeAttendedTransfer();
    Q_INVOKABLE void cancelAttendedTransfer();
    Q_INVOKABLE void switchActiveCall(int callId);

    // Account management
    Q_INVOKABLE QString saveAccount(const QString &id, const QString &displayName, const QString &username,
                                    const QString &domain, const QString &password, const QString &transport, int port,
                                    const QString &outboundProxy, const QString &stunServer, const QString &srtp,
                                    bool autoRegister);
    Q_INVOKABLE void deleteAccount(const QString &id);
    Q_INVOKABLE void setActiveAccount(const QString &id);
    Q_INVOKABLE void registerAccount(const QString &id);
    Q_INVOKABLE void unregisterAccount(const QString &id);

    // Contacts & call history
    Q_INVOKABLE int saveContact(int id, const QString &name, const QString &uri, const QString &extension = {},
                                const QString &notes = {}, bool favorite = false);
    Q_INVOKABLE void deleteContact(int id);
    Q_INVOKABLE void clearCallHistory();

    // SIP SIMPLE messaging
    Q_INVOKABLE void openChat(const QString &peerUri, const QString &peerName = {});
    Q_INVOKABLE void sendChatMessage(const QString &body);
    Q_INVOKABLE void clearConversation(const QString &peerUri);

    // Audio & video devices
    Q_INVOKABLE void setAudioInput(const QString &deviceId);
    Q_INVOKABLE void setAudioOutput(const QString &deviceId);
    Q_INVOKABLE void setVideoDevice(const QString &deviceId);
    Q_INVOKABLE void refreshDevices();
    Q_INVOKABLE void toggleCodec(const QString &codecId, bool enabled);
    Q_INVOKABLE void moveCodec(const QString &codecId, int delta);
    Q_INVOKABLE void clearSipLog();
    Q_INVOKABLE void startMicMonitor();
    Q_INVOKABLE void stopMicMonitor();
    Q_INVOKABLE void testSpeaker();

    SipEngine *engine() const { return m_engine.get(); }
    Database *database() const { return m_db.get(); }

signals:
    void statusChanged();
    void accountsChanged();
    void dialTextChanged();
    void callChanged();
    void callTimerChanged();
    void searchQueryChanged();
    void contactsChanged();
    void historyChanged();
    void messagesChanged();
    void currentChatChanged();
    void devicesChanged();
    void codecsChanged();
    void sipLogChanged();
    void closeActionChanged();
    void preferencesChanged();
    void audioSettingsChanged();
    void micLevelChanged();
    void speakerTestingChanged();
    void raiseWindowRequested();
    void trayAvailableChanged();
    void quitRequested();

private:
    void init(std::unique_ptr<SipEngine> engine, const QString &dbPath, const QString &accountsPath,
              SecretStore *secretStore, bool enableDesktopServices);
    void wireEngine();
    void loadAccounts();
    void reloadContacts();
    void reloadHistory();
    void reloadConversations();
    void reloadCurrentMessages();
    void loadCodecPreferences();
    void applyCodecOrder();
    void saveCodecPreferences();
    void updateTray();
    QString resolveTargetUri(const QString &target) const;
    QString resolveDisplayName(const QString &uri, const QString &fallback = {}) const;
    const SipAccountConfig *findAccount(const QString &id) const;
    SipAccountConfig *findAccount(const QString &id);

    std::unique_ptr<SipEngine> m_engine;
    std::unique_ptr<Database> m_db;
    std::unique_ptr<AccountStore> m_accountStore;
    SecretStore *m_secretStore = nullptr;
    std::unique_ptr<Notifier> m_notifier;
    std::unique_ptr<TrayIcon> m_tray;

    QList<SipAccountConfig> m_accounts;
    QHash<QString, QString> m_accountStates;
    QHash<QString, QString> m_accountStatusTexts;
    QString m_activeAccountId;

    QHash<int, SipCallInfo> m_calls;
    QHash<int, qint64> m_callStartTimes;
    QHash<int, bool> m_callConnected;
    int m_activeCallId = -1;
    int m_incomingCallId = -1;
    int m_transferOriginCallId = -1;
    int m_callDurationSeconds = 0;
    QTimer m_callTimer;

    QString m_dialText;
    QString m_searchQuery;
    QVariantList m_contacts;
    QVariantList m_callHistory;
    QVariantList m_conversations;

    QString m_currentChatUri;
    QString m_currentChatFallbackName;
    QVariantList m_currentMessages;

    QString m_selectedAudioInput;
    QString m_selectedAudioOutput;
    QString m_selectedVideoDevice;
    bool m_userPickedAudioInput = false;
    bool m_userPickedAudioOutput = false;
    QList<SipCodec> m_codecs;
    QStringList m_sipLogLines;
    QString m_closeAction = QStringLiteral("tray");
    bool m_notificationsEnabled = true;
    bool m_raiseOnIncomingCall = true;
    double m_inputVolume = 1.0;
    double m_outputVolume = 1.0;
    double m_ringtoneVolume = 0.8;
    int m_noiseSuppression = 50;
    double m_micLevel = 0.0;
    bool m_speakerTesting = false;
    QProcess *m_micProcess = nullptr;
    QProcess *m_testSpeakerProcess = nullptr;
    bool m_persistSettings = true;

    QString m_engineWarning;
    QString m_statusMessage;
};
