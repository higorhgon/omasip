import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1020
    height: 680
    minimumWidth: Qt.platform.os === "android" ? 0 : 360
    minimumHeight: Qt.platform.os === "android" ? 0 : 520
    visible: true
    title: "Omasip"
    color: win.glassBackground

    // Closing the window follows the user's preference (default: stay alive
    // in the system tray so incoming SIP calls keep arriving). Ctrl+Q, the
    // dedicated Quit button and the tray menu's Quit exit explicitly.
    onClosing: close => {
        if (backend.closeAction === "minimize") {
            close.accepted = false
            win.showMinimized()
        } else if (backend.closeAction === "tray" && backend.trayAvailable) {
            // Hidden only while a bar shows the tray icon to bring it back;
            // without one the window would be gone with Omasip still running.
            close.accepted = false
            win.hide()
        } else {
            Qt.exit(0)
        }
    }

    function quitApp() {
        Qt.exit(0)
    }

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property bool compact: Qt.platform.os === "android"
                                    ? Math.min(width, height) < 600
                                    : width < 820
    // Sidebar tab (desktop): 0 = Recents, 1 = Contacts, 2 = Messages
    property int sidebarTab: 0
    // Bottom nav tab (mobile/compact): 0 = Dialpad, 1 = Recents, 2 = Contacts, 3 = Messages
    property int mobileTab: 0
    // Right pane: 0 = Dialpad, 1 = Active Call, 2 = Messages thread
    property int manualRightMode: 0
    readonly property int rightMode: backend.inCall ? 1 : manualRightMode
    readonly property bool showSidebar: !compact || (!backend.inCall && mobileTab !== 0 && !(mobileTab === 3 && manualRightMode === 2))
    readonly property bool showRightPane: !compact || backend.inCall || mobileTab === 0 || (mobileTab === 3 && manualRightMode === 2)
    property bool showInCallKeypad: false
    property bool engineBannerDismissed: false
    property real sidebarWidth: 328

    function deviceNameById(list, id, fallback) {
        if (!list || list.length === 0)
            return fallback
        for (let i = 0; i < list.length; ++i) {
            if (list[i].id === id)
                return list[i].name
        }
        return list[0].name
    }

    function activeCodecSummary() {
        const list = backend.audioCodecs
        if (!list || list.length === 0)
            return "—"
        const enabled = []
        for (let i = 0; i < list.length; ++i) {
            if (list[i].enabled) {
                const raw = String(list[i].name || list[i].id || "")
                const shortName = raw.split("/")[0]
                if (shortName !== "" && enabled.indexOf(shortName) === -1)
                    enabled.push(shortName)
            }
            if (enabled.length >= 2)
                break
        }
        return enabled.length > 0 ? enabled.join(" · ") : "—"
    }

    // Omajim-matched surface tokens derived from the live Omarchy palette.
    function mixColor(base, ink, amount) {
        return Qt.rgba(
            base.r + (ink.r - base.r) * amount,
            base.g + (ink.g - base.g) * amount,
            base.b + (ink.b - base.b) * amount,
            1.0
        )
    }

    readonly property color panelColor: mixColor(theme.background, theme.foreground, 0.025)
    readonly property color glassBackground: Qt.rgba(theme.background.r, theme.background.g, theme.background.b, theme.surfaceOpacity)
    readonly property color glassPanel: Qt.rgba(panelColor.r, panelColor.g, panelColor.b, theme.surfaceOpacity)
    readonly property color hairline: mixColor(theme.background, theme.foreground, theme.light ? 0.14 : 0.16)
    readonly property color surfaceSubtle: mixColor(theme.background, theme.foreground, theme.light ? 0.04 : 0.05)
    readonly property color surfaceHover: mixColor(theme.background, theme.accent, 0.22)
    readonly property color surfacePressed: mixColor(theme.background, theme.accent, 0.30)
    readonly property color mutedText: mixColor(theme.background, theme.foreground, 0.62)
    readonly property color statusGreen: theme.colors.green || "#4CAF50"
    readonly property color statusYellow: theme.colors.yellow || "#FFC107"
    readonly property color statusRed: theme.colors.red || "#E53935"

    readonly property bool textInputFocused: activeFocusItem !== null && activeFocusItem.visible
                                             && (activeFocusItem instanceof TextInput
                                                 || activeFocusItem instanceof TextEdit)
    readonly property bool dialogOpen: shortcutsOverlay.opened || accountsDialog.opened
                                       || preferencesDialog.opened || contactDialog.opened
                                       || transferDialog.opened || confirmClearHistoryDialog.opened
                                       || statusMenu.opened || transferMenu.opened
    readonly property bool typing: dialogOpen || hintLayer.visible || textInputFocused

    Connections {
        target: backend
        function onCallChanged() {
            if (backend.inCall)
                win.contentItem.forceActiveFocus()
        }
    }

    function friendlyStatusMessage(msg) {
        if (msg === "call_declined")
            return qsTr("Call declined")
        if (msg === "call_busy")
            return qsTr("Line busy")
        if (msg === "call_unavailable")
            return qsTr("Extension unavailable")
        if (msg === "call_not_found")
            return qsTr("Extension not found")
        if (msg === "call_timeout")
            return qsTr("Call timed out")
        return msg
    }

    function accountStatusLabel(state) {
        if (state === "registered")
            return qsTr("Registered")
        if (state === "registering")
            return qsTr("Registering…")
        if (state === "failed")
            return qsTr("Registration failed")
        return qsTr("Offline")
    }

    function callStateLabel(state, onHold) {
        if (onHold)
            return qsTr("On hold")
        if (state === "calling")
            return qsTr("Calling…")
        if (state === "early")
            return qsTr("Ringing…")
        if (state === "confirmed")
            return qsTr("Connected")
        return qsTr("Disconnected")
    }

    function formatTimestamp(epochSeconds) {
        void translator.language
        if (!epochSeconds || epochSeconds <= 0)
            return ""
        const date = new Date(epochSeconds * 1000)
        return date.toLocaleTimeString(Qt.locale(), Locale.ShortFormat)
    }

    function formatDuration(secs) {
        const m = Math.floor(secs / 60)
        const s = secs % 60
        return (m < 10 ? "0" : "") + m + ":" + (s < 10 ? "0" : "") + s
    }

    // Shortcuts
    Shortcut { sequence: "?"; enabled: !win.typing; onActivated: shortcutsOverlay.open() }
    Shortcut { sequence: "F1"; onActivated: shortcutsOverlay.open() }
    Shortcut { sequence: "Ctrl+K"; onActivated: searchField.forceActiveFocus() }
    Shortcut { sequence: "Ctrl+N"; onActivated: contactDialog.openNew("") }
    Shortcut { sequence: "Ctrl+A"; onActivated: accountsDialog.open() }
    Shortcut { sequence: "Ctrl+O"; onActivated: preferencesDialog.open() }
    Shortcut { sequence: "Ctrl+Q"; onActivated: win.quitApp() }

    Shortcut { sequence: "Alt+1"; enabled: !win.dialogOpen; onActivated: win.sidebarTab = 0 }
    Shortcut { sequence: "Alt+2"; enabled: !win.dialogOpen; onActivated: win.sidebarTab = 1 }
    Shortcut { sequence: "Alt+3"; enabled: !win.dialogOpen; onActivated: win.sidebarTab = 2 }
    Shortcut { sequence: "F"; enabled: !win.textInputFocused && !hintLayer.visible; onActivated: hintLayer.start() }

    // Dialer digits work directly in normal mode (and send DTMF during a call).
    Shortcut { sequence: "0"; enabled: !win.typing; onActivated: backend.appendDigit("0") }
    Shortcut { sequence: "1"; enabled: !win.typing; onActivated: backend.appendDigit("1") }
    Shortcut { sequence: "2"; enabled: !win.typing; onActivated: backend.appendDigit("2") }
    Shortcut { sequence: "3"; enabled: !win.typing; onActivated: backend.appendDigit("3") }
    Shortcut { sequence: "4"; enabled: !win.typing; onActivated: backend.appendDigit("4") }
    Shortcut { sequence: "5"; enabled: !win.typing; onActivated: backend.appendDigit("5") }
    Shortcut { sequence: "6"; enabled: !win.typing; onActivated: backend.appendDigit("6") }
    Shortcut { sequence: "7"; enabled: !win.typing; onActivated: backend.appendDigit("7") }
    Shortcut { sequence: "8"; enabled: !win.typing; onActivated: backend.appendDigit("8") }
    Shortcut { sequence: "9"; enabled: !win.typing; onActivated: backend.appendDigit("9") }
    Shortcut { sequence: "*"; enabled: !win.typing; onActivated: backend.appendDigit("*") }
    Shortcut { sequence: "#"; enabled: !win.typing; onActivated: backend.appendDigit("#") }
    Shortcut { sequence: "Backspace"; enabled: !win.typing && !backend.inCall; onActivated: backend.backspaceDial() }
    Shortcut { sequence: "Return"; enabled: !win.typing && !backend.inCall && backend.dialText.trim() !== ""; onActivated: backend.dial(backend.dialText, false) }
    Shortcut { sequence: "Enter"; enabled: !win.typing && !backend.inCall && backend.dialText.trim() !== ""; onActivated: backend.dial(backend.dialText, false) }
    Shortcut { sequence: "Space"; enabled: !win.typing && !backend.inCall && backend.dialText.trim() !== ""; onActivated: backend.dial(backend.dialText, false) }

    Shortcut { sequence: "A"; enabled: !win.typing && backend.incomingRinging; onActivated: backend.answerIncoming(false) }
    Shortcut { sequence: "D"; enabled: !win.typing && backend.incomingRinging; onActivated: backend.declineIncoming() }
    Shortcut {
        sequence: "M"
        enabled: !win.typing && (backend.inCall || (win.rightMode === 0 && backend.dialText.trim() !== ""))
        onActivated: {
            if (backend.inCall) {
                backend.toggleMute()
            } else {
                backend.openChat(backend.dialText)
                win.manualRightMode = 2
            }
        }
    }
    Shortcut { sequence: "P"; enabled: !win.typing && backend.inCall; onActivated: backend.toggleHold() }
    Shortcut {
        sequence: "V"
        enabled: !win.typing && (backend.inCall || (win.rightMode === 0 && backend.dialText.trim() !== ""))
        onActivated: {
            if (backend.inCall)
                backend.toggleVideo()
            else
                backend.dial(backend.dialText, true)
        }
    }
    Shortcut { sequence: "K"; enabled: !win.typing && backend.inCall; onActivated: win.showInCallKeypad = !win.showInCallKeypad }
    Shortcut { sequence: "T"; enabled: !win.typing && backend.inCall; onActivated: transferMenu.open() }
    Shortcut {
        sequence: "Escape"
        enabled: !win.dialogOpen && !hintLayer.visible
        onActivated: {
            if (win.textInputFocused) {
                if (win.activeFocusItem)
                    win.activeFocusItem.focus = false
                win.contentItem.forceActiveFocus()
            } else if (backend.incomingRinging) {
                backend.declineIncoming()
            } else if (!backend.inCall && win.manualRightMode !== 0) {
                win.manualRightMode = 0
            }
        }
    }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // Incoming call banner
            // Unified Omarchy-style TopBar (matches Omajim & Omapass)
            Rectangle {
                id: topBar
                objectName: "topBar"
                Layout.fillWidth: true
                Layout.preferredHeight: 60
                color: win.glassPanel
                z: 10

                // App wordmark on the left (clickable for keyboard shortcuts, like Omajim)
                Label {
                    id: appLogo
                    visible: !win.compact || backend.activeAccountId === ""
                    anchors.left: parent.left
                    anchors.leftMargin: 18
                    anchors.verticalCenter: parent.verticalCenter
                    text: "Omasip"
                    font.pixelSize: 22
                    font.weight: Font.DemiBold
                    color: logoHover.hovered ? win.mixColor(theme.accent, theme.foreground, 0.15) : theme.accent

                    ToolTip.visible: !win.compact && logoHover.hovered
                    ToolTip.delay: 400
                    ToolTip.text: qsTr("Keyboard shortcuts") + " (?)"

                    HoverHandler {
                        id: logoHover
                        cursorShape: !win.compact ? Qt.PointingHandCursor : Qt.ArrowCursor
                    }
                    TapHandler {
                        enabled: !win.compact
                        onTapped: shortcutsOverlay.open()
                    }
                }

                // Active account & status switcher (centered on desktop, left-aligned on compact)
                Rectangle {
                    id: accountHeaderCard
                    readonly property real desktopMaxW: Math.max(120, topBar.width - 2 * (Math.max(topBarActions.width, appLogo.width) + 36))
                    readonly property real compactMaxW: Math.max(120, topBar.width - topBarActions.width - 36)

                    anchors.verticalCenter: parent.verticalCenter
                    width: Math.min(accountHeaderRow.implicitWidth + 20, win.compact ? compactMaxW : desktopMaxW)
                    x: win.compact ? 12 : Math.round((topBar.width - width) / 2)
                    height: 38
                    radius: Math.min(6, theme.radius + 2)
                    color: accountHeaderHover.hovered || statusMenu.opened ? win.surfaceHover : "transparent"


                    HoverHandler {
                        id: accountHeaderHover
                        cursorShape: Qt.PointingHandCursor
                    }
                    TapHandler {
                        onTapped: {
                            if (backend.activeAccountId === "")
                                accountsDialog.open()
                            else if (statusMenu.opened)
                                statusMenu.close()
                            else
                                statusMenu.open()
                        }
                    }

                    RowLayout {
                        id: accountHeaderRow
                        anchors.fill: parent
                        anchors.leftMargin: 10
                        anchors.rightMargin: 10
                        spacing: 8

                        Rectangle {
                            Layout.preferredWidth: 9
                            Layout.preferredHeight: 9
                            Layout.alignment: Qt.AlignVCenter
                            radius: 5
                            color: backend.activeAccountState === "registered"
                                ? win.statusGreen
                                : backend.activeAccountState === "registering"
                                    ? win.statusYellow
                                    : backend.activeAccountState === "failed"
                                        ? win.statusRed
                                        : win.mutedText
                        }

                        Label {
                            objectName: "activeAccountLabel"
                            text: backend.activeAccountLabel !== "" ? backend.activeAccountLabel : qsTr("No SIP account")
                            font.weight: Font.Medium
                            font.pixelSize: 13
                            color: theme.foreground
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                            Layout.alignment: Qt.AlignVCenter
                        }

                        AppIcon {
                            visible: backend.activeAccountId !== ""
                            Layout.preferredWidth: 13
                            Layout.preferredHeight: 13
                            Layout.alignment: Qt.AlignVCenter
                            name: "chevron-down"
                            color: win.mutedText
                        }
                    }

                    // Status switcher dropdown (Available / Offline) with full keyboard nav
                    Popup {
                        id: statusMenu
                        objectName: "statusMenu"
                        x: Math.round((accountHeaderCard.width - width) / 2)
                        y: accountHeaderCard.height + 6
                        width: Math.max(accountHeaderCard.width, 200)
                        padding: 4
                        focus: true
                        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

                        property int highlightedIndex: 0

                        function commitStatus(idx) {
                            if (idx === 0)
                                backend.registerAccount(backend.activeAccountId)
                            else
                                backend.unregisterAccount(backend.activeAccountId)
                            statusMenu.close()
                        }

                        onOpened: {
                            highlightedIndex = (backend.activeAccountState === "registered"
                                                || backend.activeAccountState === "registering") ? 0 : 1
                            statusMenuCol.forceActiveFocus()
                        }

                        background: Rectangle {
                            color: theme.background
                            border.color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.18)
                            border.width: 1
                            radius: Math.min(8, theme.radius + 3)
                        }

                        contentItem: ColumnLayout {
                            id: statusMenuCol
                            spacing: 2
                            focus: true
                            LayoutMirroring.enabled: win.rightToLeft
                            LayoutMirroring.childrenInherit: true

                            Keys.onUpPressed: event => {
                                statusMenu.highlightedIndex = (statusMenu.highlightedIndex + 1) % 2
                                event.accepted = true
                            }
                            Keys.onDownPressed: event => {
                                statusMenu.highlightedIndex = (statusMenu.highlightedIndex + 1) % 2
                                event.accepted = true
                            }
                            Keys.onReturnPressed: event => {
                                statusMenu.commitStatus(statusMenu.highlightedIndex)
                                event.accepted = true
                            }
                            Keys.onEnterPressed: event => {
                                statusMenu.commitStatus(statusMenu.highlightedIndex)
                                event.accepted = true
                            }
                            Keys.onSpacePressed: event => {
                                statusMenu.commitStatus(statusMenu.highlightedIndex)
                                event.accepted = true
                            }

                            Repeater {
                                model: [
                                    { online: true, label: qsTr("Available"), dot: win.statusGreen },
                                    { online: false, label: qsTr("Offline"), dot: win.mutedText }
                                ]
                                delegate: AbstractButton {
                                    id: statusOpt
                                    required property int index
                                    required property var modelData
                                    readonly property bool isSelected: modelData.online
                                        ? (backend.activeAccountState === "registered" || backend.activeAccountState === "registering")
                                        : (backend.activeAccountState === "unregistered" || backend.activeAccountState === "failed")
                                    readonly property bool isHighlighted: statusMenu.highlightedIndex === index

                                    Layout.fillWidth: true
                                    implicitHeight: 34
                                    padding: 0
                                    topInset: 0
                                    bottomInset: 0
                                    leftInset: 0
                                    rightInset: 0

                                    HoverHandler {
                                        id: statusOptHover
                                        cursorShape: Qt.PointingHandCursor
                                        onHoveredChanged: if (hovered) statusMenu.highlightedIndex = statusOpt.index
                                    }

                                    onClicked: statusMenu.commitStatus(statusOpt.index)

                                    contentItem: RowLayout {
                                        anchors.fill: parent
                                        anchors.leftMargin: 10
                                        anchors.rightMargin: 10
                                        spacing: 8

                                        Rectangle {
                                            Layout.preferredWidth: 8
                                            Layout.preferredHeight: 8
                                            radius: 4
                                            color: statusOpt.modelData.dot
                                        }
                                        Label {
                                            Layout.fillWidth: true
                                            text: statusOpt.modelData.label
                                            font.pixelSize: 13
                                            font.weight: statusOpt.isSelected ? Font.DemiBold : Font.Normal
                                            color: statusOpt.isSelected ? theme.accent : theme.foreground
                                            verticalAlignment: Text.AlignVCenter
                                        }
                                        AppIcon {
                                            visible: statusOpt.isSelected
                                            Layout.preferredWidth: 14
                                            Layout.preferredHeight: 14
                                            name: "check"
                                            color: theme.accent
                                        }
                                    }

                                    background: Rectangle {
                                        radius: Math.min(4, theme.radius + 1)
                                        color: statusOpt.down
                                            ? win.surfacePressed
                                            : (statusOptHover.hovered || statusOpt.isHighlighted)
                                                ? win.surfaceHover
                                                : "transparent"
                                        border.color: statusOpt.isHighlighted ? theme.accent : "transparent"
                                        border.width: statusOpt.isHighlighted ? 1 : 0
                                    }
                                }
                            }
                        }
                    }
                }

                // Right-side global action icons (matches Omajim's toolbar)
                Row {
                    id: topBarActions
                    anchors.right: parent.right
                    anchors.rightMargin: 12
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 4

                    IconButton {
                        objectName: "accountsButton"
                        implicitWidth: 36
                        implicitHeight: 36
                        iconName: "account"
                        tooltipText: qsTr("Manage SIP accounts")
                        onClicked: accountsDialog.open()
                    }
                    IconButton {
                        objectName: "devicesButton"
                        implicitWidth: 36
                        implicitHeight: 36
                        iconName: "sliders"
                        tooltipText: qsTr("Options")
                        onClicked: preferencesDialog.open()
                    }
                    IconButton {
                        objectName: "shortcutsButton"
                        visible: !win.compact
                        implicitWidth: 36
                        implicitHeight: 36
                        iconName: "keyboard"
                        tooltipText: qsTr("Keyboard shortcuts")
                        onClicked: shortcutsOverlay.open()
                    }
                    IconButton {
                        objectName: "quitButton"
                        visible: Qt.platform.os !== "android"
                        implicitWidth: 36
                        implicitHeight: 36
                        iconName: "power"
                        tooltipText: qsTr("Quit Omasip")
                        onClicked: win.quitApp()
                    }
                }

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 1
                    color: win.hairline
                }
            }

            Rectangle {
                objectName: "incomingBanner"
                visible: backend.incomingRinging
                Layout.fillWidth: true
                Layout.preferredHeight: 62
                color: theme.accent

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 18
                    anchors.rightMargin: 18
                    spacing: 12

                    AppIcon {
                        Layout.preferredWidth: 20
                        Layout.preferredHeight: 20
                        name: backend.incomingVideo ? "video" : "phone"
                        color: theme.accentForeground
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 1
                        Label {
                            text: backend.incomingVideo ? qsTr("Incoming video call") : qsTr("Incoming call")
                            color: theme.accentForeground
                            font.pixelSize: 11
                            font.weight: Font.DemiBold
                            opacity: 0.85
                        }
                        Label {
                            text: backend.incomingRemoteName
                            color: theme.accentForeground
                            font.pixelSize: 15
                            font.weight: Font.Bold
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                    }

                    AppButton {
                        objectName: "answerButton"
                        text: qsTr("Answer")
                        iconName: "phone"
                        implicitHeight: 36
                        onClicked: backend.answerIncoming(false)
                    }
                    AppButton {
                        visible: backend.incomingVideo
                        text: qsTr("Answer video")
                        iconName: "video"
                        implicitHeight: 36
                        onClicked: backend.answerIncoming(true)
                    }
                    AppButton {
                        objectName: "declineButton"
                        text: qsTr("Decline")
                        iconName: "phone-off"
                        danger: true
                        implicitHeight: 36
                        onClicked: backend.declineIncoming()
                    }
                }
            }

            // Compact PJSIP notice when built without libpjproject
            Rectangle {
                visible: !backend.realEngine && backend.engineWarning !== "" && !win.engineBannerDismissed
                Layout.fillWidth: true
                Layout.preferredHeight: 36
                color: win.surfaceSubtle

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 14
                    anchors.rightMargin: 8
                    spacing: 8

                    AppIcon {
                        Layout.preferredWidth: 14
                        Layout.preferredHeight: 14
                        name: "alert"
                        color: win.statusYellow
                    }
                    Label {
                        text: qsTr("PJSIP is not linked in this build — install libpjproject and rebuild to place live SIP calls.")
                        font.pixelSize: 12
                        color: win.mutedText
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                    }
                    IconButton {
                        iconName: "close"
                        iconSize: 13
                        implicitWidth: 26
                        implicitHeight: 26
                        onClicked: win.engineBannerDismissed = true
                    }
                }

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 1
                    color: win.hairline
                }
            }

            // Update available banner (only shown on self-updating / release builds)
            Rectangle {
                objectName: "updateBanner"
                visible: updater.available
                Layout.fillWidth: true
                Layout.preferredHeight: 40
                color: win.surfaceSubtle

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 14
                    anchors.rightMargin: 8
                    spacing: 10

                    Label {
                        Layout.fillWidth: true
                        font.pixelSize: 12
                        color: theme.foreground
                        elide: Text.ElideRight
                        text: updater.state === "downloading"
                            ? qsTr("Downloading Omasip %1… %2%").arg(updater.latestVersion).arg(Math.round(updater.progress * 100))
                            : updater.state === "installing"
                                ? qsTr("Installing Omasip %1…").arg(updater.latestVersion)
                                : updater.state === "failed"
                                    ? qsTr("Omasip %1 couldn't be installed: %2").arg(updater.latestVersion).arg(updater.errorText)
                                    : qsTr("Omasip %1 is available.").arg(updater.latestVersion)
                    }

                    AppButton {
                        primary: true
                        implicitHeight: 28
                        enabled: updater.state !== "downloading" && updater.state !== "installing"
                        text: !updater.canInstall
                            ? qsTr("Download")
                            : updater.state === "failed"
                                ? qsTr("Try again")
                                : qsTr("Update and restart")
                        onClicked: updater.update()
                    }

                    IconButton {
                        iconName: "close"
                        iconSize: 13
                        implicitWidth: 26
                        implicitHeight: 26
                        onClicked: updater.dismiss()
                    }
                }

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 1
                    color: win.hairline
                }
            }

            // Live error / status banner so SIP or audio failures are never silent
            Rectangle {
                visible: backend.statusMessage !== ""
                Layout.fillWidth: true
                Layout.preferredHeight: 38
                color: Qt.rgba(win.statusRed.r, win.statusRed.g, win.statusRed.b, 0.16)

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 14
                    anchors.rightMargin: 8
                    spacing: 8

                    AppIcon {
                        Layout.preferredWidth: 15
                        Layout.preferredHeight: 15
                        name: "alert"
                        color: win.statusRed
                    }
                    Label {
                        text: win.friendlyStatusMessage(backend.statusMessage)
                        font.pixelSize: 12
                        color: theme.foreground
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                    }
                    IconButton {
                        iconName: "close"
                        iconSize: 13
                        implicitWidth: 26
                        implicitHeight: 26
                        onClicked: backend.clearStatusMessage()
                    }
                }

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 1
                    color: win.hairline
                }
            }

            // Main workspace (two-pane on desktop, single-pane + bottom nav on compact/mobile)
            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0

                // Left sidebar: account card, search, segmented tabs, lists
                Rectangle {
                    id: sidebarPane
                    visible: win.showSidebar
                    Layout.fillWidth: win.compact
                    Layout.preferredWidth: win.compact
                        ? win.width
                        : Math.max(250, Math.min(Math.min(540, Math.round(win.width * 0.52)), Math.round(win.sidebarWidth)))
                    Layout.fillHeight: true
                    color: win.glassPanel

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 14
                        spacing: 12

                        // Sleek search field matching Omajim's background and border
                        Rectangle {
                            Layout.fillWidth: true
                            Layout.preferredHeight: 38
                            radius: Math.min(4, theme.radius + 1)
                            color: theme.background
                            border.color: searchField.activeFocus ? theme.accent : win.mixColor(theme.background, theme.foreground, 0.22)
                            border.width: searchField.activeFocus ? 1.5 : 1

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 10
                                anchors.rightMargin: 6
                                spacing: 8

                                AppIcon {
                                    Layout.preferredWidth: 15
                                    Layout.preferredHeight: 15
                                    name: "search"
                                    color: searchField.activeFocus ? theme.accent : win.mutedText
                                }

                                TextInput {
                                    id: searchField
                                    objectName: "searchField"
                                    Layout.fillWidth: true
                                    Layout.fillHeight: true
                                    verticalAlignment: TextInput.AlignVCenter
                                    color: theme.foreground
                                    selectionColor: theme.accent
                                    selectedTextColor: theme.accentForeground
                                    font.pixelSize: 13
                                    clip: true
                                    text: backend.searchQuery
                                    onTextChanged: backend.searchQuery = text
                                    Keys.onEscapePressed: { focus = false; win.contentItem.forceActiveFocus() }

                                    Label {
                                        anchors.fill: parent
                                        verticalAlignment: Text.AlignVCenter
                                        visible: searchField.text === ""
                                        text: qsTr("Search contacts, calls, messages…")
                                        color: win.mutedText
                                        font.pixelSize: 13
                                        elide: Text.ElideRight
                                    }
                                }

                                IconButton {
                                    visible: searchField.text !== ""
                                    iconName: "close"
                                    iconSize: 13
                                    implicitWidth: 26
                                    implicitHeight: 26
                                    onClicked: backend.searchQuery = ""
                                }
                            }
                        }

                        // Segmented control for sidebar tabs (desktop only; mobile uses bottom nav)
                        AppSegmented {
                            visible: !win.compact
                            Layout.fillWidth: true
                            options: [qsTr("Recents"), qsTr("Contacts"), qsTr("Messages")]
                            currentIndex: win.sidebarTab
                            onPicked: idx => win.sidebarTab = idx
                        }

                        // Tab contents
                        StackLayout {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            currentIndex: win.sidebarTab

                            // 0: Recents
                            Item {
                                ColumnLayout {
                                    anchors.fill: parent
                                    spacing: 8

                                    ListView {
                                        id: historyList
                                        objectName: "historyList"
                                        Layout.fillWidth: true
                                        Layout.fillHeight: true
                                        clip: true
                                        spacing: 4
                                        model: backend.callHistory

                                        delegate: Rectangle {
                                            required property var modelData
                                            width: ListView.view.width
                                            height: 54
                                            radius: Math.min(6, theme.radius + 2)
                                            color: hoverRec.hovered ? win.surfaceHover : "transparent"

                                            HoverHandler { id: hoverRec }

                                            RowLayout {
                                                anchors.fill: parent
                                                anchors.leftMargin: 10
                                                anchors.rightMargin: 6
                                                spacing: 10

                                                AppIcon {
                                                    Layout.preferredWidth: 16
                                                    Layout.preferredHeight: 16
                                                    name: modelData.direction === "incoming" ? "call-in" : "call-out"
                                                    color: modelData.status === "missed" ? win.statusRed : win.statusGreen
                                                }

                                                ColumnLayout {
                                                    Layout.fillWidth: true
                                                    spacing: 1
                                                    Label {
                                                        text: modelData.remoteName
                                                        font.weight: Font.Medium
                                                        font.pixelSize: 13
                                                        elide: Text.ElideRight
                                                        Layout.fillWidth: true
                                                    }
                                                    Label {
                                                        text: win.formatTimestamp(modelData.startedAt)
                                                              + (modelData.duration > 0 ? " · " + win.formatDuration(modelData.duration) : "")
                                                        font.pixelSize: 11
                                                        color: win.mutedText
                                                        elide: Text.ElideRight
                                                        Layout.fillWidth: true
                                                    }
                                                }

                                                IconButton {
                                                    iconName: "phone"
                                                    tooltipText: qsTr("Call")
                                                    onClicked: backend.dial(modelData.remoteUri, false)
                                                }
                                            }
                                        }

                                        ColumnLayout {
                                            anchors.centerIn: parent
                                            visible: historyList.count === 0
                                            spacing: 10
                                            width: parent.width - 32

                                            AppIcon {
                                                Layout.preferredWidth: 28
                                                Layout.preferredHeight: 28
                                                Layout.alignment: Qt.AlignHCenter
                                                name: "clock"
                                                color: win.mutedText
                                                opacity: 0.6
                                            }
                                            Label {
                                                text: qsTr("No recent calls")
                                                color: win.mutedText
                                                font.pixelSize: 13
                                                horizontalAlignment: Text.AlignHCenter
                                                Layout.fillWidth: true
                                            }
                                        }
                                    }

                                    AppButton {
                                        visible: historyList.count > 0
                                        Layout.fillWidth: true
                                        ghost: true
                                        iconName: "trash"
                                        text: qsTr("Clear history")
                                        onClicked: confirmClearHistoryDialog.open()
                                    }
                                }
                            }

                            // 1: Contacts
                            Item {
                                ColumnLayout {
                                    anchors.fill: parent
                                    spacing: 8

                                    ListView {
                                        id: contactsList
                                        objectName: "contactsList"
                                        Layout.fillWidth: true
                                        Layout.fillHeight: true
                                        clip: true
                                        spacing: 4
                                        model: backend.contacts

                                        delegate: Rectangle {
                                            required property var modelData
                                            width: ListView.view.width
                                            height: 56
                                            radius: Math.min(6, theme.radius + 2)
                                            color: hoverContact.hovered ? win.surfaceHover : "transparent"

                                            HoverHandler { id: hoverContact }

                                            RowLayout {
                                                anchors.fill: parent
                                                anchors.leftMargin: 10
                                                anchors.rightMargin: 6
                                                spacing: 6

                                                AppIcon {
                                                    visible: Boolean(modelData.favorite)
                                                    Layout.preferredWidth: 14
                                                    Layout.preferredHeight: 14
                                                    name: "star"
                                                    color: theme.accent
                                                }

                                                ColumnLayout {
                                                    Layout.fillWidth: true
                                                    spacing: 1
                                                    Label {
                                                        text: modelData.name
                                                        font.weight: Font.Medium
                                                        font.pixelSize: 13
                                                        elide: Text.ElideRight
                                                        Layout.fillWidth: true
                                                    }
                                                    Label {
                                                        text: modelData.extension !== "" ? modelData.extension : modelData.uri
                                                        font.pixelSize: 11
                                                        color: win.mutedText
                                                        elide: Text.ElideRight
                                                        Layout.fillWidth: true
                                                    }
                                                }

                                                IconButton {
                                                    iconName: "phone"
                                                    tooltipText: qsTr("Call")
                                                    onClicked: backend.dial(modelData.uri, false)
                                                }
                                                IconButton {
                                                    iconName: "message"
                                                    tooltipText: qsTr("Message")
                                                    onClicked: {
                                                        backend.openChat(modelData.uri, modelData.name)
                                                        win.manualRightMode = 2
                                                        if (win.compact)
                                                            win.mobileTab = 3
                                                    }
                                                }
                                                IconButton {
                                                    iconName: "edit"
                                                    tooltipText: qsTr("Edit")
                                                    onClicked: contactDialog.openEdit(modelData)
                                                }
                                            }
                                        }

                                        ColumnLayout {
                                            anchors.centerIn: parent
                                            visible: contactsList.count === 0
                                            spacing: 10
                                            width: parent.width - 32

                                            AppIcon {
                                                Layout.preferredWidth: 28
                                                Layout.preferredHeight: 28
                                                Layout.alignment: Qt.AlignHCenter
                                                name: "users"
                                                color: win.mutedText
                                                opacity: 0.6
                                            }
                                            Label {
                                                text: qsTr("No contacts yet")
                                                color: win.mutedText
                                                font.pixelSize: 13
                                                horizontalAlignment: Text.AlignHCenter
                                                Layout.fillWidth: true
                                            }
                                        }
                                    }

                                    AppButton {
                                        objectName: "newContactButton"
                                        Layout.fillWidth: true
                                        primary: true
                                        iconName: "plus"
                                        text: qsTr("New contact")
                                        onClicked: contactDialog.openNew("")
                                    }
                                }
                            }

                            // 2: Messages
                            Item {
                                ColumnLayout {
                                    anchors.fill: parent
                                    spacing: 8

                                    ListView {
                                        id: conversationsList
                                        objectName: "conversationsList"
                                        Layout.fillWidth: true
                                        Layout.fillHeight: true
                                        clip: true
                                        spacing: 4
                                        model: backend.conversations

                                        delegate: Rectangle {
                                            required property var modelData
                                            width: ListView.view.width
                                            height: 58
                                            radius: Math.min(6, theme.radius + 2)
                                            color: (backend.currentChatUri === modelData.peerUri && win.rightMode === 2)
                                                ? win.surfaceHover
                                                : hoverConv.hovered
                                                    ? win.surfaceSubtle
                                                    : "transparent"

                                            HoverHandler {
                                                id: hoverConv
                                                cursorShape: Qt.PointingHandCursor
                                            }

                                            TapHandler {
                                                onTapped: {
                                                    backend.openChat(modelData.peerUri, modelData.peerName)
                                                    win.manualRightMode = 2
                                                    if (win.compact)
                                                        win.mobileTab = 3
                                                }
                                            }

                                            ColumnLayout {
                                                anchors.fill: parent
                                                anchors.leftMargin: 10
                                                anchors.rightMargin: 10
                                                anchors.topMargin: 8
                                                anchors.bottomMargin: 8
                                                spacing: 2
                                                RowLayout {
                                                    Layout.fillWidth: true
                                                    Label {
                                                        text: modelData.peerName
                                                        font.weight: Font.Medium
                                                        font.pixelSize: 13
                                                        elide: Text.ElideRight
                                                        Layout.fillWidth: true
                                                    }
                                                    Label {
                                                        text: win.formatTimestamp(modelData.sentAt)
                                                        font.pixelSize: 11
                                                        color: win.mutedText
                                                    }
                                                }
                                                Label {
                                                    text: modelData.lastBody
                                                    font.pixelSize: 12
                                                    color: win.mutedText
                                                    elide: Text.ElideRight
                                                    Layout.fillWidth: true
                                                }
                                            }
                                        }

                                        ColumnLayout {
                                            anchors.centerIn: parent
                                            visible: conversationsList.count === 0
                                            spacing: 10
                                            width: parent.width - 32

                                            AppIcon {
                                                Layout.preferredWidth: 28
                                                Layout.preferredHeight: 28
                                                Layout.alignment: Qt.AlignHCenter
                                                name: "message"
                                                color: win.mutedText
                                                opacity: 0.6
                                            }
                                            Label {
                                                text: qsTr("No SIP messages yet")
                                                color: win.mutedText
                                                font.pixelSize: 13
                                                horizontalAlignment: Text.AlignHCenter
                                                Layout.fillWidth: true
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                // Hairline divider (desktop only)
                // Resizable desktop splitter between sidebar and right pane (double-click resets)
                Item {
                    id: sidebarSplitter
                    objectName: "sidebarSplitter"
                    visible: !win.compact
                    Layout.preferredWidth: 1
                    Layout.fillHeight: true
                    z: 20

                    Rectangle {
                        anchors.horizontalCenter: parent.horizontalCenter
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        width: splitterArea.pressed || splitterArea.containsMouse ? 2 : 1
                        color: splitterArea.pressed || splitterArea.containsMouse ? theme.accent : win.hairline

                    }

                    MouseArea {
                        id: splitterArea
                        anchors.horizontalCenter: parent.horizontalCenter
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        width: 9
                        hoverEnabled: true
                        cursorShape: Qt.SplitHCursor

                        property real pressGlobalX: 0
                        property real startWidth: 328

                        onPressed: mouse => {
                            pressGlobalX = mapToGlobal(mouse.x, mouse.y).x
                            startWidth = sidebarPane.width
                        }
                        onPositionChanged: mouse => {
                            if (!pressed)
                                return
                            const gx = mapToGlobal(mouse.x, mouse.y).x
                            const delta = win.rightToLeft ? (pressGlobalX - gx) : (gx - pressGlobalX)
                            const maxW = Math.min(540, Math.round(win.width * 0.52))
                            win.sidebarWidth = Math.max(250, Math.min(maxW, startWidth + delta))
                        }
                        onDoubleClicked: win.sidebarWidth = 328
                    }
                }

                // Right pane: Dialpad / Active Call / Message Thread
                StackLayout {
                    visible: win.showRightPane
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    currentIndex: win.rightMode

                    // Mode 0: Refined Swiss Softphone Dialpad
                    Item {
                        id: dialPane
                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: win.compact ? 10 : 20
                            spacing: win.compact ? 8 : 12

                            Item { Layout.fillHeight: true }

                            // Framed dialpad card: scales up comfortably on large screens, stays compact on mobile
                            Rectangle {
                                id: dialCard
                                readonly property bool tightVertical: dialPane.height < 470
                                readonly property bool spacious: !win.compact && dialPane.width >= 640 && dialPane.height >= 620
                                readonly property int keyHeight: Math.max(36, Math.min(spacious ? 68 : 52, Math.floor((dialPane.height - (win.compact ? 168 : (spacious ? 260 : 204))) / 4)))
                                readonly property int actionHeight: spacious ? 50 : (tightVertical ? 40 : 44)
                                readonly property int inputHeight: spacious ? 60 : (tightVertical ? 44 : 50)
                                readonly property int cardPad: win.compact ? 4 : (spacious ? 26 : 18)

                                Layout.alignment: Qt.AlignHCenter
                                Layout.fillWidth: true
                                Layout.maximumWidth: spacious ? 500 : 408
                                implicitHeight: dialCardCol.implicitHeight + cardPad * 2
                                radius: Math.min(12, theme.radius + 6)
                                color: win.compact ? "transparent" : win.surfaceSubtle
                                border.color: win.compact ? "transparent" : win.hairline
                                border.width: win.compact ? 0 : 1

                                ColumnLayout {
                                    id: dialCardCol
                                    anchors.fill: parent
                                    anchors.margins: dialCard.cardPad
                                    spacing: dialCard.spacious ? 16 : (dialCard.tightVertical ? 10 : 12)

                                    // Dial input surface
                                    Rectangle {
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: dialCard.inputHeight
                                        radius: Math.min(8, theme.radius + 3)
                                        color: theme.background
                                        border.color: dialField.activeFocus ? theme.accent : win.hairline
                                        border.width: dialField.activeFocus ? 1.5 : 1

                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 14
                                            anchors.rightMargin: 8
                                            spacing: 6

                                            TextInput {
                                                id: dialField
                                                objectName: "dialField"
                                                Layout.fillWidth: true
                                                Layout.fillHeight: true
                                                verticalAlignment: TextInput.AlignVCenter
                                                color: theme.foreground
                                                selectionColor: theme.accent
                                                selectedTextColor: theme.accentForeground
                                                font.pixelSize: dialCard.spacious ? 25 : (dialCard.tightVertical ? 19 : 21)
                                                font.weight: Font.Medium
                                                clip: true
                                                text: backend.dialText
                                                onTextChanged: backend.dialText = text
                                                onAccepted: backend.dial(text, false)
                                                Keys.onEscapePressed: { focus = false; win.contentItem.forceActiveFocus() }

                                                Label {
                                                    anchors.fill: parent
                                                    verticalAlignment: Text.AlignVCenter
                                                    visible: dialField.text === ""
                                                    text: qsTr("Extension or SIP URI")
                                                    color: win.mutedText
                                                    font.pixelSize: 15
                                                    elide: Text.ElideRight
                                                }
                                            }

                                            IconButton {
                                                visible: backend.dialText !== ""
                                                iconName: "plus"
                                                tooltipText: qsTr("New contact")
                                                onClicked: contactDialog.openNew(backend.dialText)
                                            }
                                            IconButton {
                                                enabled: backend.dialText !== ""
                                                iconName: "backspace"
                                                tooltipText: qsTr("Clear")
                                                onClicked: backend.backspaceDial()
                                            }
                                        }
                                    }

                                    // Tactile 3x4 DTMF keypad (always LTR even in RTL locales)
                                    GridLayout {
                                        Layout.fillWidth: true
                                        LayoutMirroring.enabled: false
                                        LayoutMirroring.childrenInherit: true
                                        columns: 3
                                        columnSpacing: dialCard.spacious ? 10 : (dialCard.tightVertical ? 6 : 8)
                                        rowSpacing: dialCard.spacious ? 10 : (dialCard.tightVertical ? 6 : 8)

                                        Repeater {
                                            model: [
                                                { d: "1", sub: "" },
                                                { d: "2", sub: "ABC" },
                                                { d: "3", sub: "DEF" },
                                                { d: "4", sub: "GHI" },
                                                { d: "5", sub: "JKL" },
                                                { d: "6", sub: "MNO" },
                                                { d: "7", sub: "PQRS" },
                                                { d: "8", sub: "TUV" },
                                                { d: "9", sub: "WXYZ" },
                                                { d: "*", sub: "" },
                                                { d: "0", sub: "+" },
                                                { d: "#", sub: "" }
                                            ]
                                            delegate: AbstractButton {
                                                id: dtmfKey
                                                required property var modelData
                                                Layout.fillWidth: true
                                                Layout.preferredWidth: 1
                                                Layout.preferredHeight: dialCard.keyHeight
                                                padding: 0
                                                topInset: 0
                                                bottomInset: 0
                                                leftInset: 0
                                                rightInset: 0
                                                focusPolicy: Qt.NoFocus

                                                HoverHandler {
                                                    id: dtmfHover
                                                    cursorShape: Qt.PointingHandCursor
                                                }

                                                contentItem: ColumnLayout {
                                                    spacing: 0
                                                    Item { Layout.fillHeight: true }
                                                    Label {
                                                        text: dtmfKey.modelData.d
                                                        font.pixelSize: dialCard.spacious ? 24 : (dialCard.keyHeight < 44 ? 17 : 19)
                                                        font.weight: Font.Medium
                                                        color: theme.foreground
                                                        Layout.alignment: Qt.AlignHCenter
                                                    }
                                                    Label {
                                                        visible: dtmfKey.modelData.sub !== ""
                                                        text: dtmfKey.modelData.sub
                                                        font.pixelSize: dialCard.spacious ? 10 : 9
                                                        font.weight: Font.Medium
                                                        font.letterSpacing: 1.2
                                                        color: win.mutedText
                                                        Layout.alignment: Qt.AlignHCenter
                                                    }
                                                    Item { Layout.fillHeight: true }
                                                }

                                                background: Rectangle {
                                                    radius: Math.min(8, theme.radius + 3)
                                                    color: dtmfKey.down
                                                        ? win.surfacePressed
                                                        : dtmfHover.hovered
                                                            ? win.surfaceHover
                                                            : theme.background
                                                    border.color: dtmfKey.visualFocus ? theme.accent : win.hairline
                                                    border.width: dtmfKey.visualFocus ? 1.5 : 1

                                                }

                                                onClicked: backend.appendDigit(dtmfKey.modelData.d)
                                            }
                                        }
                                    }

                                    // Primary Call + secondary Video & Message actions (never clip on narrow widths)
                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 8

                                        AppButton {
                                            objectName: "callButton"
                                            Layout.fillWidth: true
                                            Layout.minimumWidth: 108
                                            Layout.preferredHeight: dialCard.actionHeight
                                            primary: true
                                            iconName: "phone"
                                            text: qsTr("Call")
                                            enabled: backend.dialText.trim() !== ""
                                            onClicked: backend.dial(backend.dialText, false)
                                        }

                                        AppButton {
                                            objectName: "videoCallButton"
                                            Layout.preferredHeight: dialCard.actionHeight
                                            leftPadding: dialCard.width < 360 ? 10 : 14
                                            rightPadding: dialCard.width < 360 ? 10 : 14
                                            iconName: "video"
                                            text: dialCard.width < 350 ? "" : qsTr("Video")
                                            ToolTip.visible: hovered && text === ""
                                            ToolTip.text: qsTr("Video")
                                            enabled: backend.dialText.trim() !== ""
                                            onClicked: backend.dial(backend.dialText, true)
                                        }

                                        AppButton {
                                            objectName: "messageDialButton"
                                            Layout.preferredHeight: dialCard.actionHeight
                                            leftPadding: dialCard.width < 360 ? 10 : 14
                                            rightPadding: dialCard.width < 360 ? 10 : 14
                                            iconName: "message"
                                            text: dialCard.width < 350 ? "" : qsTr("Message")
                                            ToolTip.visible: hovered && text === ""
                                            ToolTip.text: qsTr("Message")
                                            enabled: backend.dialText.trim() !== ""
                                            onClicked: {
                                                backend.openChat(backend.dialText)
                                                win.manualRightMode = 2
                                                if (win.compact)
                                                    win.mobileTab = 3
                                            }
                                        }
                                    }
                                }
                            }

                            // Subtle keyboard hint footer (only when there is comfortable desktop width)
                            RowLayout {
                                visible: !win.compact && dialPane.width >= 440
                                Layout.alignment: Qt.AlignHCenter
                                spacing: 14
                                opacity: 0.72

                                Repeater {
                                    model: [
                                        { k: "Ctrl+K", t: qsTr("Focus search") },
                                        { k: "Ctrl+A", t: qsTr("SIP Accounts") },
                                        { k: "?", t: qsTr("Keyboard shortcuts") }
                                    ]
                                    delegate: RowLayout {
                                        required property var modelData
                                        spacing: 5
                                        Rectangle {
                                            radius: Math.min(4, theme.radius + 1)
                                            color: win.surfaceSubtle
                                            border.color: win.hairline
                                            border.width: 1
                                            implicitWidth: hintKey.implicitWidth + 10
                                            implicitHeight: hintKey.implicitHeight + 4
                                            Label {
                                                id: hintKey
                                                anchors.centerIn: parent
                                                text: modelData.k
                                                font.family: "monospace"
                                                font.pixelSize: 10
                                                color: win.mutedText
                                            }
                                        }
                                        Label {
                                            text: modelData.t
                                            font.pixelSize: 11
                                            color: win.mutedText
                                        }
                                    }
                                }
                            }

                            Item { Layout.fillHeight: true }
                        }
                    }

                    // Mode 1: Active Call
                    Item {
                        id: activeCallPane
                        readonly property bool mobileCall: width < 460
                        readonly property bool mediumCall: width >= 460 && width < 660

                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: activeCallPane.mobileCall ? 16 : 28
                            spacing: activeCallPane.mobileCall ? 14 : 18

                            // Multi-call bar when more than one call is active
                            RowLayout {
                                visible: backend.activeCalls.length > 1
                                Layout.fillWidth: true
                                spacing: 8

                                Repeater {
                                    model: backend.activeCalls
                                    delegate: AppButton {
                                        required property var modelData
                                        Layout.fillWidth: true
                                        primary: modelData.active
                                        text: modelData.remoteName + (modelData.onHold ? " (" + qsTr("On hold") + ")" : "")
                                        onClicked: backend.switchActiveCall(modelData.callId)
                                    }
                                }
                            }

                            Item { Layout.fillHeight: true }

                            // Video frame area (only shown when video is active)
                            Rectangle {
                                visible: backend.callVideoEnabled || backend.callRemoteVideoActive
                                Layout.fillWidth: true
                                Layout.maximumWidth: 640
                                Layout.alignment: Qt.AlignHCenter
                                Layout.preferredHeight: activeCallPane.mobileCall ? 190 : 260
                                radius: Math.min(12, theme.radius + 6)
                                color: win.surfaceSubtle
                                border.color: win.hairline
                                border.width: 1

                                ColumnLayout {
                                    anchors.centerIn: parent
                                    width: parent.width - 24
                                    spacing: 8
                                    AppIcon {
                                        Layout.preferredWidth: 32
                                        Layout.preferredHeight: 32
                                        Layout.alignment: Qt.AlignHCenter
                                        name: "video"
                                        color: theme.accent
                                    }
                                    Label {
                                        text: qsTr("Video call active")
                                        font.weight: Font.DemiBold
                                        font.pixelSize: 16
                                        Layout.fillWidth: true
                                        horizontalAlignment: Text.AlignHCenter
                                        elide: Text.ElideRight
                                    }
                                    Label {
                                        text: backend.callRemoteName
                                        color: win.mutedText
                                        Layout.fillWidth: true
                                        horizontalAlignment: Text.AlignHCenter
                                        elide: Text.ElideMiddle
                                    }
                                }
                            }

                            ColumnLayout {
                                Layout.fillWidth: true
                                Layout.maximumWidth: 560
                                Layout.alignment: Qt.AlignHCenter
                                spacing: 6

                                Label {
                                    objectName: "activeCallName"
                                    text: backend.callRemoteName
                                    font.pixelSize: activeCallPane.mobileCall ? 20 : 26
                                    font.weight: Font.DemiBold
                                    Layout.fillWidth: true
                                    horizontalAlignment: Text.AlignHCenter
                                    elide: Text.ElideMiddle
                                }
                                Label {
                                    visible: backend.callRemoteUri !== "" && backend.callRemoteUri !== backend.callRemoteName
                                    text: backend.callRemoteUri
                                    font.pixelSize: 13
                                    color: win.mutedText
                                    Layout.fillWidth: true
                                    horizontalAlignment: Text.AlignHCenter
                                    elide: Text.ElideMiddle
                                }
                                Label {
                                    objectName: "activeCallState"
                                    text: win.callStateLabel(backend.callState, backend.callOnHold)
                                          + (backend.callState === "confirmed" ? " · " + backend.callDurationText : "")
                                    font.pixelSize: 14
                                    font.weight: Font.Medium
                                    color: theme.accent
                                    Layout.fillWidth: true
                                    horizontalAlignment: Text.AlignHCenter
                                }
                            }

                            // Inline DTMF keypad during a call
                            GridLayout {
                                visible: win.showInCallKeypad
                                Layout.alignment: Qt.AlignHCenter
                                LayoutMirroring.enabled: false
                                LayoutMirroring.childrenInherit: true
                                columns: 3
                                columnSpacing: 8
                                rowSpacing: 8

                                Repeater {
                                    model: ["1", "2", "3", "4", "5", "6", "7", "8", "9", "*", "0", "#"]
                                    delegate: AppButton {
                                        required property string modelData
                                        Layout.preferredWidth: activeCallPane.mobileCall ? 76 : 64
                                        Layout.preferredHeight: 42
                                        text: modelData
                                        onClicked: backend.sendDtmf(modelData)
                                    }
                                }
                            }

                            // Attended transfer consultation bar (stacks cleanly on narrow/mobile screens)
                            Rectangle {
                                visible: backend.attendedTransferPending
                                Layout.fillWidth: true
                                Layout.maximumWidth: 580
                                Layout.alignment: Qt.AlignHCenter
                                implicitHeight: consultCol.implicitHeight + 20
                                radius: Math.min(8, theme.radius + 3)
                                color: win.surfaceSubtle
                                border.color: theme.accent
                                border.width: 1

                                GridLayout {
                                    id: consultCol
                                    anchors.fill: parent
                                    anchors.margins: 10
                                    columns: activeCallPane.width < 520 ? 1 : 2
                                    columnSpacing: 10
                                    rowSpacing: 8

                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 8

                                        AppIcon {
                                            Layout.preferredWidth: 16
                                            Layout.preferredHeight: 16
                                            name: "transfer"
                                            color: theme.accent
                                        }
                                        Label {
                                            Layout.fillWidth: true
                                            text: qsTr("Consulting before transferring %1").arg(backend.transferOriginName)
                                            font.pixelSize: 13
                                            elide: Text.ElideRight
                                        }
                                    }

                                    RowLayout {
                                        Layout.fillWidth: activeCallPane.width < 520
                                        Layout.alignment: activeCallPane.width < 520 ? Qt.AlignRight : Qt.AlignVCenter
                                        spacing: 8

                                        AppButton {
                                            primary: true
                                            Layout.fillWidth: activeCallPane.width < 520
                                            implicitHeight: 34
                                            text: qsTr("Complete transfer")
                                            onClicked: backend.completeAttendedTransfer()
                                        }
                                        AppButton {
                                            ghost: true
                                            implicitHeight: 34
                                            text: qsTr("Cancel")
                                            onClicked: backend.cancelAttendedTransfer()
                                        }
                                    }
                                }
                            }

                            // Call control buttons: 2-col + full-width Hang up on mobile, 3x2 on medium, 6x1 on wide desktop
                            GridLayout {
                                id: callControlsGrid
                                Layout.fillWidth: activeCallPane.mobileCall || activeCallPane.mediumCall
                                Layout.maximumWidth: activeCallPane.mobileCall ? 360 : (activeCallPane.mediumCall ? 460 : 900)
                                Layout.alignment: Qt.AlignHCenter
                                columns: activeCallPane.mobileCall ? 2 : (activeCallPane.mediumCall ? 3 : 6)
                                columnSpacing: activeCallPane.mobileCall ? 8 : 10
                                rowSpacing: activeCallPane.mobileCall ? 8 : 10

                                AppButton {
                                    objectName: "muteButton"
                                    Layout.fillWidth: activeCallPane.mobileCall || activeCallPane.mediumCall
                                    Layout.preferredWidth: (activeCallPane.mobileCall || activeCallPane.mediumCall) ? 1 : -1
                                    Layout.preferredHeight: activeCallPane.mobileCall ? 44 : 38
                                    primary: backend.callMuted
                                    iconName: backend.callMuted ? "mic-off" : "mic"
                                    text: backend.callMuted ? qsTr("Unmute") : qsTr("Mute")
                                    onClicked: backend.toggleMute()
                                }
                                AppButton {
                                    objectName: "holdButton"
                                    Layout.fillWidth: activeCallPane.mobileCall || activeCallPane.mediumCall
                                    Layout.preferredWidth: (activeCallPane.mobileCall || activeCallPane.mediumCall) ? 1 : -1
                                    Layout.preferredHeight: activeCallPane.mobileCall ? 44 : 38
                                    primary: backend.callOnHold
                                    iconName: backend.callOnHold ? "play" : "pause"
                                    text: backend.callOnHold ? qsTr("Resume") : qsTr("Hold")
                                    onClicked: backend.toggleHold()
                                }
                                AppButton {
                                    objectName: "videoToggleButton"
                                    Layout.fillWidth: activeCallPane.mobileCall || activeCallPane.mediumCall
                                    Layout.preferredWidth: (activeCallPane.mobileCall || activeCallPane.mediumCall) ? 1 : -1
                                    Layout.preferredHeight: activeCallPane.mobileCall ? 44 : 38
                                    primary: backend.callVideoEnabled
                                    iconName: backend.callVideoEnabled ? "video" : "video-off"
                                    text: qsTr("Video")
                                    onClicked: backend.toggleVideo()
                                }
                                AppButton {
                                    Layout.fillWidth: activeCallPane.mobileCall || activeCallPane.mediumCall
                                    Layout.preferredWidth: (activeCallPane.mobileCall || activeCallPane.mediumCall) ? 1 : -1
                                    Layout.preferredHeight: activeCallPane.mobileCall ? 44 : 38
                                    primary: win.showInCallKeypad
                                    iconName: "keypad"
                                    text: qsTr("Keypad")
                                    onClicked: win.showInCallKeypad = !win.showInCallKeypad
                                }
                                AppButton {
                                    id: transferBtn
                                    objectName: "transferButton"
                                    Layout.fillWidth: activeCallPane.mobileCall || activeCallPane.mediumCall
                                    Layout.preferredWidth: (activeCallPane.mobileCall || activeCallPane.mediumCall) ? 1 : -1
                                    Layout.columnSpan: activeCallPane.mobileCall ? 2 : 1
                                    Layout.preferredHeight: activeCallPane.mobileCall ? 44 : 38
                                    iconName: "transfer"
                                    text: qsTr("Transfer")
                                    onClicked: {
                                        if (transferMenu.opened)
                                            transferMenu.close()
                                        else
                                            transferMenu.open()
                                    }

                                    Popup {
                                        id: transferMenu
                                        objectName: "transferMenu"
                                        x: Math.round((transferBtn.width - width) / 2)
                                        y: -height - 6
                                        width: Math.min(224, activeCallPane.width - 24)
                                        padding: 4
                                        focus: true
                                        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

                                        property int highlightedIndex: 0

                                        function triggerOption(idx) {
                                            transferMenu.close()
                                            if (idx === 0)
                                                transferDialog.openAttended()
                                            else
                                                transferDialog.openBlind()
                                        }

                                        onOpened: {
                                            highlightedIndex = 0
                                            transferMenuCol.forceActiveFocus()
                                        }

                                        background: Rectangle {
                                            color: theme.background
                                            border.color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.18)
                                            border.width: 1
                                            radius: Math.min(8, theme.radius + 3)
                                        }

                                        contentItem: ColumnLayout {
                                            id: transferMenuCol
                                            spacing: 2
                                            focus: true
                                            LayoutMirroring.enabled: win.rightToLeft
                                            LayoutMirroring.childrenInherit: true

                                            Keys.onUpPressed: event => {
                                                transferMenu.highlightedIndex = (transferMenu.highlightedIndex + 1) % 2
                                                event.accepted = true
                                            }
                                            Keys.onDownPressed: event => {
                                                transferMenu.highlightedIndex = (transferMenu.highlightedIndex + 1) % 2
                                                event.accepted = true
                                            }
                                            Keys.onReturnPressed: event => {
                                                transferMenu.triggerOption(transferMenu.highlightedIndex)
                                                event.accepted = true
                                            }
                                            Keys.onEnterPressed: event => {
                                                transferMenu.triggerOption(transferMenu.highlightedIndex)
                                                event.accepted = true
                                            }
                                            Keys.onSpacePressed: event => {
                                                transferMenu.triggerOption(transferMenu.highlightedIndex)
                                                event.accepted = true
                                            }

                                            Repeater {
                                                model: [
                                                    { label: qsTr("Attended transfer"), icon: "phone" },
                                                    { label: qsTr("Direct transfer"), icon: "transfer" }
                                                ]
                                                delegate: AbstractButton {
                                                    id: xferOpt
                                                    required property int index
                                                    required property var modelData
                                                    readonly property bool isHighlighted: transferMenu.highlightedIndex === index

                                                    Layout.fillWidth: true
                                                    implicitHeight: 36
                                                    padding: 0
                                                    topInset: 0
                                                    bottomInset: 0
                                                    leftInset: 0
                                                    rightInset: 0
                                                    hoverEnabled: true

                                                    HoverHandler {
                                                        cursorShape: Qt.PointingHandCursor
                                                        onHoveredChanged: if (hovered) transferMenu.highlightedIndex = xferOpt.index
                                                    }

                                                    onClicked: transferMenu.triggerOption(xferOpt.index)

                                                    contentItem: RowLayout {
                                                        anchors.fill: parent
                                                        anchors.leftMargin: 10
                                                        anchors.rightMargin: 10
                                                        spacing: 8

                                                        AppIcon {
                                                            Layout.preferredWidth: 14
                                                            Layout.preferredHeight: 14
                                                            name: xferOpt.modelData.icon
                                                            color: xferOpt.isHighlighted ? theme.accent : win.mutedText
                                                        }
                                                        Label {
                                                            Layout.fillWidth: true
                                                            text: xferOpt.modelData.label
                                                            font.pixelSize: 13
                                                            color: theme.foreground
                                                            verticalAlignment: Text.AlignVCenter
                                                        }
                                                    }

                                                    background: Rectangle {
                                                        radius: Math.min(4, theme.radius + 1)
                                                        color: xferOpt.down
                                                            ? win.surfacePressed
                                                            : (xferOpt.hovered || xferOpt.isHighlighted)
                                                                ? win.surfaceHover
                                                                : "transparent"
                                                        border.color: xferOpt.isHighlighted ? theme.accent : "transparent"
                                                        border.width: xferOpt.isHighlighted ? 1 : 0
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                                AppButton {
                                    objectName: "hangupButton"
                                    Layout.fillWidth: activeCallPane.mobileCall || activeCallPane.mediumCall
                                    Layout.columnSpan: activeCallPane.mobileCall ? 2 : 1
                                    Layout.preferredHeight: activeCallPane.mobileCall ? 48 : 38
                                    danger: true
                                    iconName: "phone-off"
                                    text: qsTr("Hang up")
                                    onClicked: backend.hangup()
                                }
                            }

                            Item { Layout.fillHeight: true }
                        }
                    }

                    // Mode 2: SIP SIMPLE Messages thread
                    Item {
                        id: chatPane
                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: chatPane.width < 460 ? 12 : 18
                            spacing: 12

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 10

                                IconButton {
                                    iconName: "arrow-left"
                                    tooltipText: qsTr("Dialpad")
                                    onClicked: win.manualRightMode = 0
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 1
                                    Label {
                                        objectName: "chatPeerName"
                                        text: backend.currentChatName
                                        font.weight: Font.DemiBold
                                        font.pixelSize: 15
                                        elide: Text.ElideRight
                                        Layout.fillWidth: true
                                    }
                                    Label {
                                        visible: backend.currentChatUri !== "" && backend.currentChatUri !== backend.currentChatName
                                        text: backend.currentChatUri
                                        font.pixelSize: 11
                                        color: win.mutedText
                                        elide: Text.ElideMiddle
                                        Layout.fillWidth: true
                                    }
                                }

                                AppButton {
                                    ghost: true
                                    iconName: "phone"
                                    text: chatPane.width < 420 ? "" : qsTr("Call")
                                    leftPadding: chatPane.width < 420 ? 10 : 14
                                    rightPadding: chatPane.width < 420 ? 10 : 14
                                    ToolTip.visible: hovered && text === ""
                                    ToolTip.text: qsTr("Call")
                                    onClicked: backend.dial(backend.currentChatUri, false)
                                }
                                AppButton {
                                    ghost: true
                                    iconName: "video"
                                    text: chatPane.width < 420 ? "" : qsTr("Video")
                                    leftPadding: chatPane.width < 420 ? 10 : 14
                                    rightPadding: chatPane.width < 420 ? 10 : 14
                                    ToolTip.visible: hovered && text === ""
                                    ToolTip.text: qsTr("Video")
                                    onClicked: backend.dial(backend.currentChatUri, true)
                                }
                            }

                            Rectangle {
                                Layout.fillWidth: true
                                Layout.preferredHeight: 1
                                color: win.hairline
                            }

                            ListView {
                                id: messageList
                                objectName: "messageList"
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                clip: true
                                spacing: 8
                                model: backend.currentMessages
                                onCountChanged: positionViewAtEnd()

                                delegate: Item {
                                    required property var modelData
                                    width: ListView.view.width
                                    height: bubble.height

                                    Rectangle {
                                        id: bubble
                                        width: Math.min(parent.width * 0.72, msgText.implicitWidth + 24)
                                        height: msgCol.implicitHeight + 16
                                        anchors.right: modelData.direction === "outgoing" ? parent.right : undefined
                                        anchors.left: modelData.direction !== "outgoing" ? parent.left : undefined
                                        radius: Math.min(10, theme.radius + 4)
                                        color: modelData.direction === "outgoing" ? theme.accent : win.surfaceSubtle
                                        border.color: modelData.direction === "outgoing" ? "transparent" : win.hairline
                                        border.width: modelData.direction === "outgoing" ? 0 : 1

                                        ColumnLayout {
                                            id: msgCol
                                            anchors.fill: parent
                                            anchors.margins: 8
                                            spacing: 3

                                            Label {
                                                id: msgText
                                                text: modelData.body
                                                wrapMode: Text.Wrap
                                                font.pixelSize: 13
                                                Layout.fillWidth: true
                                                color: modelData.direction === "outgoing" ? theme.accentForeground : theme.foreground
                                            }
                                            Label {
                                                text: win.formatTimestamp(modelData.sentAt)
                                                font.pixelSize: 10
                                                opacity: 0.72
                                                color: modelData.direction === "outgoing" ? theme.accentForeground : win.mutedText
                                                Layout.alignment: Qt.AlignRight
                                            }
                                        }
                                    }
                                }

                                ColumnLayout {
                                    anchors.centerIn: parent
                                    visible: messageList.count === 0
                                    spacing: 10
                                    AppIcon {
                                        Layout.preferredWidth: 28
                                        Layout.preferredHeight: 28
                                        Layout.alignment: Qt.AlignHCenter
                                        name: "message"
                                        color: win.mutedText
                                        opacity: 0.6
                                    }
                                    Label {
                                        text: qsTr("Send a SIP message to start the conversation")
                                        color: win.mutedText
                                        font.pixelSize: 13
                                    }
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8

                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: 42
                                    radius: Math.min(6, theme.radius + 2)
                                    color: win.surfaceSubtle
                                    border.color: chatInput.activeFocus ? theme.accent : win.hairline
                                    border.width: chatInput.activeFocus ? 1.5 : 1

                                    TextInput {
                                        id: chatInput
                                        objectName: "chatInput"
                                        anchors.fill: parent
                                        anchors.leftMargin: 12
                                        anchors.rightMargin: 12
                                        verticalAlignment: TextInput.AlignVCenter
                                        color: theme.foreground
                                        selectionColor: theme.accent
                                        selectedTextColor: theme.accentForeground
                                        font.pixelSize: 13
                                        clip: true
                                        onAccepted: {
                                            if (text.trim() !== "") {
                                                backend.sendChatMessage(text)
                                                text = ""
                                            }
                                        }
                                        Keys.onEscapePressed: { focus = false; win.contentItem.forceActiveFocus() }

                                        Label {
                                            anchors.fill: parent
                                            verticalAlignment: Text.AlignVCenter
                                            visible: chatInput.text === ""
                                            text: qsTr("Write a SIP message…")
                                            color: win.mutedText
                                            font.pixelSize: 13
                                            elide: Text.ElideRight
                                        }
                                    }
                                }

                                AppButton {
                                    objectName: "sendMessageButton"
                                    primary: true
                                    iconName: "send"
                                    text: qsTr("Send")
                                    implicitHeight: 42
                                    enabled: chatInput.text.trim() !== ""
                                    onClicked: {
                                        backend.sendChatMessage(chatInput.text)
                                        chatInput.text = ""
                                    }
                                }
                            }
                        }
                    }
                }
            }
            // Discrete desktop bottom status bar (active mic, speaker, codecs, quick access to Options)
            Rectangle {
                id: desktopStatusBar
                objectName: "desktopStatusBar"
                visible: !win.compact
                Layout.fillWidth: true
                Layout.preferredHeight: 30
                color: win.glassPanel

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    height: 1
                    color: win.hairline
                }

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    spacing: 6

                    // Active microphone button -> opens Options / Devices
                    AbstractButton {
                        id: statusMicBtn
                        objectName: "statusMicButton"
                        Layout.maximumWidth: Math.max(160, Math.round(win.width * 0.28))
                        Layout.preferredHeight: 24
                        padding: 0
                        topInset: 0
                        bottomInset: 0
                        leftInset: 0
                        rightInset: 0
                        hoverEnabled: true
                        focusPolicy: Qt.NoFocus

                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                        ToolTip.visible: hovered
                        ToolTip.delay: 350
                        ToolTip.text: qsTr("Microphone") + ": " + win.deviceNameById(backend.audioInputDevices, backend.selectedAudioInput, qsTr("No devices detected"))

                        onClicked: {
                            preferencesDialog.currentTab = 1
                            preferencesDialog.open()
                        }

                        contentItem: RowLayout {
                            spacing: 6
                            Item { Layout.preferredWidth: 4 }
                            AppIcon {
                                Layout.preferredWidth: 12
                                Layout.preferredHeight: 12
                                Layout.alignment: Qt.AlignVCenter
                                name: backend.callMuted ? "mic-off" : "mic"
                                color: backend.callMuted ? win.statusRed : win.mutedText
                            }
                            Label {
                                Layout.fillWidth: true
                                Layout.alignment: Qt.AlignVCenter
                                text: win.deviceNameById(backend.audioInputDevices, backend.selectedAudioInput, qsTr("No devices detected"))
                                font.pixelSize: 11
                                color: win.mutedText
                                elide: Text.ElideRight
                                verticalAlignment: Text.AlignVCenter
                            }
                            Label {
                                Layout.alignment: Qt.AlignVCenter
                                text: Math.round(backend.inputVolume * 100) + "%"
                                font.pixelSize: 10
                                font.family: "monospace"
                                color: win.mutedText
                                opacity: 0.78
                            }
                            Item { Layout.preferredWidth: 4 }
                        }

                        background: Rectangle {
                            radius: Math.min(4, theme.radius + 1)
                            color: statusMicBtn.down ? win.surfacePressed
                                 : statusMicBtn.hovered ? win.surfaceHover : "transparent"
                        }
                    }

                    Rectangle {
                        Layout.preferredWidth: 1
                        Layout.preferredHeight: 14
                        color: win.hairline
                    }

                    // Active speaker button -> opens Options / Devices
                    AbstractButton {
                        id: statusSpeakerBtn
                        objectName: "statusSpeakerButton"
                        Layout.maximumWidth: Math.max(160, Math.round(win.width * 0.28))
                        Layout.preferredHeight: 24
                        padding: 0
                        topInset: 0
                        bottomInset: 0
                        leftInset: 0
                        rightInset: 0
                        hoverEnabled: true
                        focusPolicy: Qt.NoFocus

                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                        ToolTip.visible: hovered
                        ToolTip.delay: 350
                        ToolTip.text: qsTr("Speaker / Headset") + ": " + win.deviceNameById(backend.audioOutputDevices, backend.selectedAudioOutput, qsTr("No devices detected"))

                        onClicked: {
                            preferencesDialog.currentTab = 1
                            preferencesDialog.open()
                        }

                        contentItem: RowLayout {
                            spacing: 6
                            Item { Layout.preferredWidth: 4 }
                            AppIcon {
                                Layout.preferredWidth: 12
                                Layout.preferredHeight: 12
                                Layout.alignment: Qt.AlignVCenter
                                name: "speaker"
                                color: win.mutedText
                            }
                            Label {
                                Layout.fillWidth: true
                                Layout.alignment: Qt.AlignVCenter
                                text: win.deviceNameById(backend.audioOutputDevices, backend.selectedAudioOutput, qsTr("No devices detected"))
                                font.pixelSize: 11
                                color: win.mutedText
                                elide: Text.ElideRight
                                verticalAlignment: Text.AlignVCenter
                            }
                            Label {
                                Layout.alignment: Qt.AlignVCenter
                                text: Math.round(backend.outputVolume * 100) + "%"
                                font.pixelSize: 10
                                font.family: "monospace"
                                color: win.mutedText
                                opacity: 0.78
                            }
                            Item { Layout.preferredWidth: 4 }
                        }

                        background: Rectangle {
                            radius: Math.min(4, theme.radius + 1)
                            color: statusSpeakerBtn.down ? win.surfacePressed
                                 : statusSpeakerBtn.hovered ? win.surfaceHover : "transparent"
                        }
                    }

                    Item { Layout.fillWidth: true }

                    // Active/preferred codec button -> opens Options / Codecs
                    AbstractButton {
                        id: statusCodecBtn
                        objectName: "statusCodecButton"
                        Layout.preferredHeight: 24
                        padding: 0
                        topInset: 0
                        bottomInset: 0
                        leftInset: 0
                        rightInset: 0
                        hoverEnabled: true
                        focusPolicy: Qt.NoFocus

                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                        ToolTip.visible: hovered
                        ToolTip.delay: 350
                        ToolTip.text: qsTr("Codecs")

                        onClicked: {
                            preferencesDialog.currentTab = 2
                            preferencesDialog.open()
                        }

                        contentItem: RowLayout {
                            spacing: 5
                            Item { Layout.preferredWidth: 4 }
                            Label {
                                text: win.activeCodecSummary()
                                font.pixelSize: 11
                                font.family: "monospace"
                                color: backend.inCall ? theme.accent : win.mutedText
                                verticalAlignment: Text.AlignVCenter
                            }
                            Item { Layout.preferredWidth: 4 }
                        }

                        background: Rectangle {
                            radius: Math.min(4, theme.radius + 1)
                            color: statusCodecBtn.down ? win.surfacePressed
                                 : statusCodecBtn.hovered ? win.surfaceHover : "transparent"
                        }
                    }

                    Rectangle {
                        Layout.preferredWidth: 1
                        Layout.preferredHeight: 14
                        color: win.hairline
                    }

                    // Engine / SIP Log quick button -> opens Options / SIP Log
                    AbstractButton {
                        id: statusEngineBtn
                        objectName: "statusEngineButton"
                        Layout.preferredHeight: 24
                        padding: 0
                        topInset: 0
                        bottomInset: 0
                        leftInset: 0
                        rightInset: 0
                        hoverEnabled: true
                        focusPolicy: Qt.NoFocus

                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                        ToolTip.visible: hovered
                        ToolTip.delay: 350
                        ToolTip.text: qsTr("SIP Log")

                        onClicked: {
                            preferencesDialog.currentTab = 3
                            preferencesDialog.open()
                        }

                        contentItem: RowLayout {
                            spacing: 5
                            Item { Layout.preferredWidth: 4 }
                            Label {
                                text: backend.engineName
                                font.pixelSize: 11
                                color: win.mutedText
                                verticalAlignment: Text.AlignVCenter
                            }
                            Item { Layout.preferredWidth: 4 }
                        }

                        background: Rectangle {
                            radius: Math.min(4, theme.radius + 1)
                            color: statusEngineBtn.down ? win.surfacePressed
                                 : statusEngineBtn.hovered ? win.surfaceHover : "transparent"
                        }
                    }
                }
            }

            // Mobile / compact bottom navigation bar (4 primary tabs, 56px tall, >=48px touch targets)
            Rectangle {
                id: mobileBottomNav
                objectName: "mobileBottomNav"
                visible: win.compact && !backend.inCall
                Layout.fillWidth: true
                Layout.preferredHeight: 58
                color: win.glassPanel

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    height: 1
                    color: win.hairline
                }

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 6
                    anchors.rightMargin: 6
                    spacing: 4

                    Repeater {
                        model: [
                            { tab: 0, side: -1, icon: "keypad", label: qsTr("Dialpad") },
                            { tab: 1, side: 0, icon: "clock", label: qsTr("Recents") },
                            { tab: 2, side: 1, icon: "users", label: qsTr("Contacts") },
                            { tab: 3, side: 2, icon: "message", label: qsTr("Messages") }
                        ]
                        delegate: AbstractButton {
                            id: navBtn
                            required property var modelData
                            readonly property bool active: win.mobileTab === modelData.tab

                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            Layout.fillHeight: true
                            padding: 0
                            topInset: 0
                            bottomInset: 0
                            leftInset: 0
                            rightInset: 0

                            HoverHandler {
                                id: navHover
                                cursorShape: Qt.PointingHandCursor
                            }

                            onClicked: {
                                win.mobileTab = modelData.tab
                                if (modelData.side >= 0)
                                    win.sidebarTab = modelData.side
                                if (modelData.tab !== 3)
                                    win.manualRightMode = 0
                            }

                            contentItem: ColumnLayout {
                                spacing: 3
                                Item { Layout.fillHeight: true }
                                AppIcon {
                                    Layout.preferredWidth: 18
                                    Layout.preferredHeight: 18
                                    Layout.alignment: Qt.AlignHCenter
                                    name: navBtn.modelData.icon
                                    color: navBtn.active ? theme.accent : win.mutedText
                                }
                                Label {
                                    text: navBtn.modelData.label
                                    font.pixelSize: 11
                                    font.weight: navBtn.active ? Font.DemiBold : Font.Normal
                                    color: navBtn.active ? theme.accent : win.mutedText
                                    elide: Text.ElideRight
                                    Layout.alignment: Qt.AlignHCenter
                                }
                                Item { Layout.fillHeight: true }
                            }

                            background: Rectangle {
                                radius: Math.min(6, theme.radius + 2)
                                color: navBtn.down ? win.surfacePressed
                                     : navHover.hovered ? win.surfaceHover : "transparent"
                            }
                        }
                    }
                }
            }
        }
    }

    ShortcutsOverlay { id: shortcutsOverlay; objectName: "shortcutsOverlay" }
    AccountsDialog { id: accountsDialog; objectName: "accountsDialog" }
    PreferencesDialog { id: preferencesDialog; objectName: "preferencesDialog" }
    ContactDialog { id: contactDialog; objectName: "contactDialog" }
    TransferDialog { id: transferDialog; objectName: "transferDialog" }
    ConfirmDialog {
        id: confirmClearHistoryDialog
        objectName: "confirmClearHistoryDialog"
        titleText: qsTr("Clear call history?")
        messageText: qsTr("All recent call records will be permanently removed from this device.")
        confirmText: qsTr("Clear history")
        destructive: true
        onConfirmed: backend.clearCallHistory()
    }

    HintLayer {
        id: hintLayer
        hostWindow: win
        parent: Overlay.overlay
        z: 2000
    }
}
