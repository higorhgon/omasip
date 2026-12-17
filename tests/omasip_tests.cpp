#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include "accountstore.h"
#include "backend.h"
#include "database.h"
#include "fakesipengine.h"
#include "linkhints.h"
#include "theme.h"
#include "tray.h"
#include "translator.h"
#include "updater.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

} // namespace

class OmasipTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void databaseStoresContactsHistoryAndMessages() {
        QTemporaryDir dir;
        Database db(dir.filePath("omasip.db"));
        QVERIFY(db.isOpen());

        const int cId = db.upsertContact("João Silva", "sip:1002@pbx.local", "1002", "Recepção", true);
        QVERIFY(cId > 0);
        QCOMPARE(db.contacts("joao").size(), 1);
        QCOMPARE(db.contactNameForUri("sip:1002@pbx.local"), QString("João Silva"));

        const int hId = db.addCallRecord("acc1", "sip:1002@pbx.local", "", "outgoing", "answered", false, 45);
        QVERIFY(hId > 0);
        const QVariantList hist = db.callHistory();
        QCOMPARE(hist.size(), 1);
        QCOMPARE(hist.first().toMap().value("remoteName").toString(), QString("João Silva"));
        QCOMPARE(hist.first().toMap().value("duration").toInt(), 45);

        const int mId = db.addMessage("acc1", "sip:1002@pbx.local", "", "incoming", "Olá, pode atender?", true);
        QVERIFY(mId > 0);
        QCOMPARE(db.conversations().size(), 1);
        QCOMPARE(db.messagesForPeer("sip:1002@pbx.local").size(), 1);

        QVERIFY(db.deleteContact(cId));
        QCOMPARE(db.contacts().size(), 0);
    }

    void accountStoreSavesAtomicallyWithoutPasswords() {
        QTemporaryDir dir;
        AccountStore store(dir.filePath("accounts.json"));
        SipAccountConfig cfg;
        cfg.id = "ext-1001";
        cfg.displayName = "Mesa 01";
        cfg.username = "1001";
        cfg.domain = "pbx.empresa.local";
        cfg.password = "super-secret-password";
        cfg.transport = "tls";
        cfg.port = 5061;
        cfg.srtp = "mandatory";

        QString err;
        QVERIFY2(store.save({cfg}, &err), qPrintable(err));

        QFile raw(store.path());
        QVERIFY(raw.open(QIODevice::ReadOnly));
        QVERIFY(!raw.readAll().contains("super-secret-password"));

        const auto loaded = store.load();
        QCOMPARE(loaded.size(), 1);
        QCOMPARE(loaded.first().username, QString("1001"));
        QCOMPARE(loaded.first().transport, QString("tls"));
        QCOMPARE(loaded.first().port, 5061);
        QVERIFY(loaded.first().password.isEmpty());
    }

    void backendCallLifecycleMessagingAndDevices() {
        QTemporaryDir dir;
        auto fake = std::make_unique<FakeSipEngine>();
        auto *fakePtr = fake.get();
        SecretStore secrets(nullptr, dir.filePath("missing-secret-tool"));
        Backend backend(std::move(fake), dir.filePath("test.db"), dir.filePath("accounts.json"), &secrets, false);

        const QString accId = backend.saveAccount("", "Ramal 1001", "1001", "pbx.local", "pass123",
                                                  "udp", 5060, "", "", "optional", true);
        QVERIFY(!accId.isEmpty());
        QCOMPARE(backend.activeAccountState(), QString("registered"));

        // Outbound call + remote answer + mute + hold + video + DTMF + transfer
        backend.dial("1002", false);
        QVERIFY(backend.inCall());
        QCOMPARE(backend.callRemoteUri(), QString("sip:1002@pbx.local"));
        fakePtr->simulateRemoteAnswer(backend.callId());
        QCOMPARE(backend.callState(), QString("confirmed"));

        backend.toggleMute();
        QVERIFY(backend.callMuted());
        backend.toggleHold();
        QVERIFY(backend.callOnHold());
        backend.toggleVideo();
        QVERIFY(backend.callVideoEnabled());
        backend.sendDtmf("123#");
        QCOMPARE(fakePtr->lastDtmf(), QString("123#"));

        backend.blindTransfer("1005");
        QCOMPARE(fakePtr->lastTransferTarget(), QString("sip:1005@pbx.local"));
        QVERIFY(!backend.inCall());
        QCOMPARE(backend.callHistory().size(), 1);

        // Incoming call + answer + hangup
        const int incId = fakePtr->simulateIncomingCall(accId, "sip:1009@pbx.local", "Suporte", true);
        QVERIFY(backend.incomingRinging());
        QCOMPARE(backend.incomingCallId(), incId);
        QVERIFY(backend.incomingVideo());
        backend.answerIncoming(true);
        QVERIFY(!backend.incomingRinging());
        QVERIFY(backend.inCall());
        backend.hangup();
        QVERIFY(!backend.inCall());
        QCOMPARE(backend.callHistory().size(), 2);

        // SIP SIMPLE messaging
        backend.openChat("1002", "Suporte");
        backend.sendChatMessage("Bom dia!");
        QCOMPARE(backend.currentMessages().size(), 1);
        fakePtr->simulateIncomingMessage(accId, "sip:1002@pbx.local", "Suporte", "Tudo certo!");
        QCOMPARE(backend.currentMessages().size(), 2);

        // Device selection & audio controls
        backend.setAudioInput("usb-mic");
        QCOMPARE(fakePtr->selectedInputDevice(), QString("usb-mic"));
        backend.setAudioOutput("usb-out");
        QCOMPARE(fakePtr->selectedOutputDevice(), QString("usb-out"));
        backend.setInputVolume(1.2);
        QCOMPARE(backend.inputVolume(), 1.2);
        backend.setOutputVolume(0.75);
        QCOMPARE(backend.outputVolume(), 0.75);
        backend.setRingtoneVolume(0.6);
        QCOMPARE(backend.ringtoneVolume(), 0.6);
        backend.setNoiseSuppression(80);
        QCOMPARE(backend.noiseSuppression(), 80);

        // Attended transfer consultation flow
        backend.dial("1010", false);
        fakePtr->simulateRemoteAnswer(backend.callId());
        backend.startAttendedTransfer("1020");
        QVERIFY(backend.attendedTransferPending());
        backend.completeAttendedTransfer();
        QVERIFY(!backend.attendedTransferPending());
        backend.hangup();

        // Codec ordering & toggling
        QVERIFY(backend.audioCodecs().size() >= 4);
        QCOMPARE(backend.audioCodecs().first().toMap().value("id").toString(), QString("PCMA/8000/1"));
        backend.moveCodec("PCMU/8000/1", -1);
        QCOMPARE(backend.audioCodecs().first().toMap().value("id").toString(), QString("PCMU/8000/1"));
        backend.toggleCodec("GSM/8000/1", false);
        bool gsmEnabled = true;
        for (const QVariant &v : backend.audioCodecs()) {
            if (v.toMap().value("id").toString() == "GSM/8000/1")
                gsmEnabled = v.toMap().value("enabled").toBool();
        }
        QVERIFY(!gsmEnabled);
    }

    void trayItemSendsItsIconAndMenu() {
        // The logo goes as pixmaps, so a bar that started before Omasip was
        // installed still draws it; the name would send it to its icon theme.
        TrayIcon tray(nullptr, false);
        QVERIFY(!tray.available());
        QVERIFY(tray.iconName().isEmpty());
        const SniIconPixmapList pixmaps = tray.iconPixmap();
        QVERIFY(pixmaps.size() >= 4);
        for (const SniIconPixmap &pixmap : pixmaps) {
            QCOMPARE(pixmap.bytes.size(), pixmap.width * pixmap.height * 4);
            // ARGB in network order: the middle of the logo isn't transparent.
            const int middle = (pixmap.height / 2 * pixmap.width + pixmap.width / 2) * 4;
            QVERIFY(uchar(pixmap.bytes.at(middle)) > 0);
        }

        // The menu shows the window, sets the status, or quits.
        TrayMenu *menu = tray.trayMenu();
        DBusMenuLayoutItem root = menu->layout();
        QCOMPARE(root.children.size(), 4);
        QCOMPARE(root.children.at(0).properties.value("label").toString(), QString("Show Omasip"));
        QCOMPARE(root.children.at(1).properties.value("label").toString(), QString("Status"));
        QCOMPARE(root.children.at(2).properties.value("type").toString(), QString("separator"));
        QCOMPARE(root.children.at(3).properties.value("label").toString(), QString("Quit Omasip"));
        QSignalSpy shown(&tray, &TrayIcon::activateRequested);
        QSignalSpy quit(&tray, &TrayIcon::quitRequested);
        QSignalSpy status(&tray, &TrayIcon::statusRequested);
        QVERIFY(menu->trigger(TrayMenu::ShowId));
        QVERIFY(menu->trigger(TrayMenu::QuitId));
        QVERIFY(!menu->trigger(TrayMenu::SeparatorId));
        QCOMPARE(shown.count(), 1);
        QCOMPARE(quit.count(), 1);

        // Without an account, neither status can be picked.
        const auto choices = [&] { return menu->layout().children.at(1).children; };
        QCOMPARE(choices().size(), 2);
        QCOMPARE(choices().at(0).properties.value("label").toString(), QString("Available"));
        QCOMPARE(choices().at(1).properties.value("label").toString(), QString("Offline"));
        QVERIFY(!choices().at(0).properties.value("enabled").toBool());
        QVERIFY(!menu->trigger(TrayMenu::AvailableId));
        QCOMPARE(status.count(), 0);

        // With one, the radio follows its registration, and a pick tells the backend,
        // and the host is told to fetch the menu again.
        QSignalSpy updated(menu, &TrayMenu::LayoutUpdated);
        menu->setAccountStatus(true, "registered");
        QCOMPARE(updated.count(), 1);
        QVERIFY(choices().at(0).properties.value("enabled").toBool());
        QCOMPARE(choices().at(0).properties.value("toggle-state").toInt(), 1);
        QCOMPARE(choices().at(1).properties.value("toggle-state").toInt(), 0);
        menu->setAccountStatus(true, "failed");
        QCOMPARE(choices().at(0).properties.value("toggle-state").toInt(), 0);
        QCOMPARE(choices().at(1).properties.value("toggle-state").toInt(), 1);
        QVERIFY(menu->trigger(TrayMenu::AvailableId));
        QVERIFY(menu->trigger(TrayMenu::OfflineId));
        QCOMPARE(status.count(), 2);
        QCOMPARE(status.at(0).at(0).toBool(), true);
        QCOMPARE(status.at(1).at(0).toBool(), false);
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects (if the
        // first process has already finished).
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(theme.radius(), 4);
        QTest::qWait(300);
        const int baseline = lines(hypr.filePath("calls"));
        QVERIFY(baseline >= 1 && baseline <= 2);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), baseline);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), baseline);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), baseline + 1);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowLoadsAndAnswersTheKeyboard() {
        // A temp language, theme, and fake SIP engine so the test never depends on desktop state.
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        auto fake = std::make_unique<FakeSipEngine>();
        auto *fakePtr = fake.get();
        SecretStore secrets(nullptr, dir.filePath("missing-secret-tool"));
        Backend backend(std::move(fake), dir.filePath("ui.db"), dir.filePath("accounts.json"), &secrets, false);
        const QString accId = backend.saveAccount("", "Ramal 1001", "1001", "pbx.local", "pass",
                                                  "udp", 5060, "", "", "optional", true);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        LinkHints linkHints;
        engine.rootContext()->setContextProperty("linkHints", &linkHints);
        Updater updater(Updater::Kind::None, dir.filePath("updater.ini"), "", "0.1.0");
        engine.rootContext()->setContextProperty("updater", &updater);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        // Accent foreground contrast on the highlighted Call button when enabled.
        backend.setDialText("1002");
        auto *callButton = item(window->contentItem(), "callButton");
        QVERIFY(callButton);
        QCOMPARE(callButton->property("fgColor").value<QColor>(), theme.accentForeground());

        // Shortcuts overlay opens on '?' and closes on Escape.
        auto *help = window->findChild<QObject *>("shortcutsOverlay");
        QVERIFY(help);
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        // Pressing Escape inside a text input leaves typing mode so Vimium 'F' works again.
        auto *searchField = item(window->contentItem(), "searchField");
        QVERIFY(searchField);
        searchField->forceActiveFocus();
        QTRY_VERIFY(searchField->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!searchField->hasActiveFocus());

        // Vimium link hints open on 'F' with clickable targets and close on Escape.
        auto *hints = item(window->contentItem(), "hintLayer");
        QVERIFY(hints);
        QTest::keyClick(window, Qt::Key_F);
        QTRY_VERIFY(hints->isVisible());
        QVERIFY(hints->property("targets").toList().size() > 5);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!hints->isVisible());

        // Simulate incoming call, decline with 'D', then another incoming call: answer with 'A', mute 'M', pause 'P', hang up Esc.
        fakePtr->simulateIncomingCall(accId, "sip:2001@pbx.local", "Carlos", false);
        QTRY_VERIFY(backend.incomingRinging());
        QTest::keyClick(window, Qt::Key_D);
        QTRY_VERIFY(!backend.incomingRinging());

        fakePtr->simulateIncomingCall(accId, "sip:2000@pbx.local", "Maria", false);
        auto *banner = item(window->contentItem(), "incomingBanner");
        QVERIFY(banner);
        QTRY_VERIFY(banner->isVisible());

        QTest::keyClick(window, Qt::Key_A);
        QTRY_VERIFY(backend.inCall());
        QTest::keyClick(window, Qt::Key_M);
        QTRY_VERIFY(backend.callMuted());
        QTest::keyClick(window, Qt::Key_P);
        QTRY_VERIFY(backend.callOnHold());
        // Pressing Escape must NOT accidentally hang up an active call.
        QTest::keyClick(window, Qt::Key_Escape);
        QVERIFY(backend.inCall());
        backend.hangup();
        QTRY_VERIFY(!backend.inCall());

        // Typing digits in normal mode fills dialText, and Return/Space starts the call.
        backend.setDialText("");
        QTest::keyClick(window, Qt::Key_1);
        QTest::keyClick(window, Qt::Key_0);
        QTest::keyClick(window, Qt::Key_2);
        QTest::keyClick(window, Qt::Key_2);
        QCOMPARE(backend.dialText(), QString("1022"));
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_VERIFY(backend.inCall());
        backend.hangup();
        QTRY_VERIFY(!backend.inCall());

        // Remote 403 rejection on outgoing call maps cleanly to "call_declined".
        backend.dial("1022", false);
        QVERIFY(backend.inCall());
        fakePtr->simulateRemoteHangup(backend.callId(), QStringLiteral("403 Forbidden"));
        QCOMPARE(backend.statusMessage(), QStringLiteral("call_declined"));

        // The accounts dialog answers Tab and the arrow keys like Preferences does.
        auto *accounts = window->findChild<QObject *>("accountsDialog");
        QVERIFY(accounts);
        QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
        QTRY_VERIFY(accounts->property("opened").toBool());
        auto *accountsContent = accounts->property("contentItem").value<QQuickItem *>();
        QVERIFY(accountsContent);
        const auto focused = [&](const char *name) {
            auto *target = item(accountsContent, name);
            auto *focus = window->activeFocusItem();
            return target && focus && (target == focus || target->isAncestorOf(focus));
        };
        QTRY_VERIFY(focused("accountList"));
        QTest::keyClick(window, Qt::Key_Down);
        QTRY_VERIFY(focused("addNewAccountButton"));
        QTest::keyClick(window, Qt::Key_Up);
        QTRY_VERIFY(focused("accountList"));
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_VERIFY(focused("accountUsernameField"));
        QTest::keyClick(window, Qt::Key_Tab);
        QTRY_VERIFY(focused("accountDomainField"));
        QTest::keyClick(window, Qt::Key_Down);
        QTRY_VERIFY(focused("accountPasswordField"));
        QTest::keyClick(window, Qt::Key_Up);
        QTRY_VERIFY(focused("accountDomainField"));
        QTest::keyClick(window, Qt::Key_Backtab, Qt::ShiftModifier);
        QTRY_VERIFY(focused("accountUsernameField"));
        QTest::keyClick(window, Qt::Key_Up);
        QTRY_VERIFY(focused("accountDisplayNameField"));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!accounts->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(OmasipTests)
#include "omasip_tests.moc"
