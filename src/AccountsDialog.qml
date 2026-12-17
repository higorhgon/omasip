import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Popup {
    id: root
    anchors.centerIn: Overlay.overlay
    width: Math.min(showingForm ? 608 : 528, Overlay.overlay ? Overlay.overlay.width - 24 : 528)
    modal: true
    focus: true
    padding: width < 420 ? 16 : 24
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property color hairline: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, theme.light ? 0.12 : 0.11)
    readonly property color mutedText: theme.colors.muted || Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.58)
    property string editingId: ""
    property bool showingForm: false

    function resetForm() {
        editingId = ""
        displayNameField.text = ""
        usernameField.text = ""
        domainField.text = ""
        passwordField.text = ""
        transportBox.currentIndex = 0
        portField.text = "5060"
        proxyField.text = ""
        srtpBox.currentIndex = 0
        autoRegCheck.checked = true
    }

    function openNewForm() {
        resetForm()
        showingForm = true
        usernameField.forceInputFocus()
    }

    function loadAccount(acc) {
        editingId = acc.id
        displayNameField.text = acc.displayName
        usernameField.text = acc.username
        domainField.text = acc.domain
        passwordField.text = ""
        const tIdx = ["udp", "tcp", "tls"].indexOf(acc.transport)
        transportBox.currentIndex = tIdx >= 0 ? tIdx : 0
        portField.text = String(acc.port || 5060)
        proxyField.text = acc.outboundProxy || ""
        const sIdx = ["disabled", "optional", "mandatory"].indexOf(acc.srtp)
        srtpBox.currentIndex = sIdx >= 0 ? sIdx : 0
        autoRegCheck.checked = acc.autoRegister
        showingForm = true
        usernameField.forceInputFocus()
    }

    function focusList() {
        if (accountList.count > 0)
            accountList.forceActiveFocus()
        else
            addNewAccountButton.forceActiveFocus()
    }

    onOpened: {
        showingForm = false
        editingId = ""
        focusList()
    }
    onShowingFormChanged: {
        if (!showingForm && opened)
            focusList()
    }

    Overlay.modal: Rectangle {
        color: Qt.rgba(0, 0, 0, theme.light ? 0.35 : 0.62)
    }

    background: Rectangle {
        color: theme.background
        border.color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.16)
        border.width: 1
        radius: Math.min(10, theme.radius + 4)
    }

    contentItem: ColumnLayout {
        implicitWidth: root.showingForm ? 560 : 480
        spacing: 16
        LayoutMirroring.enabled: root.rightToLeft
        LayoutMirroring.childrenInherit: true

        // Modal header
        RowLayout {
            Layout.fillWidth: true
            spacing: 10

            IconButton {
                visible: root.showingForm
                iconName: "arrow-left"
                tooltipText: qsTr("Back")
                onClicked: root.showingForm = false
            }

            AppIcon {
                visible: !root.showingForm
                Layout.preferredWidth: 18
                Layout.preferredHeight: 18
                name: "account"
                color: theme.accent
            }

            Label {
                text: !root.showingForm
                    ? qsTr("Manage SIP accounts")
                    : (root.editingId === "" ? qsTr("New SIP account") : qsTr("Edit SIP account"))
                font.pixelSize: 17
                font.weight: Font.DemiBold
                Layout.fillWidth: true
            }

            IconButton {
                iconName: "close"
                iconSize: 15
                onClicked: root.close()
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: root.hairline
        }

        // View 0: Existing accounts list
        ColumnLayout {
            visible: !root.showingForm
            Layout.fillWidth: true
            spacing: 14

            ListView {
                id: accountList
                objectName: "accountList"
                Layout.fillWidth: true
                Layout.preferredHeight: count === 0 ? 110 : Math.min(280, count * 60)
                clip: true
                spacing: 8
                activeFocusOnTab: count > 0
                keyNavigationEnabled: true
                model: backend.accounts

                // Up/Down walk the accounts, Return edits, Space makes the
                // selected account active; past the last one, Down reaches
                // the add button.
                Keys.onDownPressed: event => {
                    if (currentIndex < count - 1)
                        incrementCurrentIndex()
                    else
                        addNewAccountButton.forceActiveFocus(Qt.TabFocusReason)
                    event.accepted = true
                }
                Keys.onUpPressed: event => {
                    if (currentIndex > 0)
                        decrementCurrentIndex()
                    event.accepted = true
                }
                Keys.onReturnPressed: event => {
                    if (currentIndex >= 0 && currentIndex < count) {
                        root.loadAccount(backend.accounts[currentIndex])
                        event.accepted = true
                    }
                }
                Keys.onEnterPressed: event => {
                    if (currentIndex >= 0 && currentIndex < count) {
                        root.loadAccount(backend.accounts[currentIndex])
                        event.accepted = true
                    }
                }
                Keys.onSpacePressed: event => {
                    if (currentIndex >= 0 && currentIndex < count) {
                        const acc = backend.accounts[currentIndex]
                        if (!acc.active)
                            backend.setActiveAccount(acc.id)
                        event.accepted = true
                    }
                }

                delegate: Rectangle {
                    required property var modelData
                    readonly property bool keyboardCurrent: accountList.activeFocus && ListView.isCurrentItem
                    width: ListView.view.width
                    height: 54
                    radius: Math.min(6, theme.radius + 2)
                    color: modelData.active || keyboardCurrent
                        ? Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.08)
                        : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.03)
                    border.color: keyboardCurrent || modelData.active ? theme.accent : root.hairline
                    border.width: keyboardCurrent ? 2 : 1

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 12
                        anchors.rightMargin: 8
                        spacing: 10

                        Rectangle {
                            Layout.preferredWidth: 10
                            Layout.preferredHeight: 10
                            radius: 5
                            color: modelData.state === "registered"
                                ? (theme.colors.green || "#4CAF50")
                                : modelData.state === "failed"
                                    ? (theme.colors.red || "#E53935")
                                    : root.mutedText
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Label {
                                text: modelData.displayName !== "" ? modelData.displayName : modelData.aor
                                font.weight: Font.DemiBold
                                font.pixelSize: 13
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }
                            Label {
                                text: modelData.aor + " · " + modelData.transport.toUpperCase()
                                font.pixelSize: 11
                                color: root.mutedText
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }
                        }

                        AppButton {
                            text: modelData.active ? qsTr("Active") : qsTr("Use")
                            enabled: !modelData.active
                            ghost: true
                            implicitHeight: 32
                            onClicked: backend.setActiveAccount(modelData.id)
                        }
                        IconButton {
                            iconName: "edit"
                            tooltipText: qsTr("Edit")
                            onClicked: root.loadAccount(modelData)
                        }
                        IconButton {
                            iconName: "trash"
                            tooltipText: qsTr("Remove")
                            iconColor: theme.colors.red || "#E53935"
                            onClicked: backend.deleteAccount(modelData.id)
                        }
                    }
                }

                Rectangle {
                    anchors.fill: parent
                    visible: accountList.count === 0
                    radius: Math.min(6, theme.radius + 2)
                    color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.03)
                    border.color: root.hairline
                    border.width: 1

                    ColumnLayout {
                        anchors.centerIn: parent
                        spacing: 6
                        AppIcon {
                            Layout.preferredWidth: 24
                            Layout.preferredHeight: 24
                            Layout.alignment: Qt.AlignHCenter
                            name: "account"
                            color: root.mutedText
                            opacity: 0.6
                        }
                        Label {
                            text: qsTr("No SIP accounts configured yet")
                            font.pixelSize: 13
                            color: root.mutedText
                        }
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                AppButton {
                    id: addNewAccountButton
                    objectName: "addNewAccountButton"
                    KeyNavigation.up: accountList.count > 0 ? accountList : null
                    primary: true
                    iconName: "plus"
                    implicitHeight: 38
                    text: qsTr("Add new account")
                    onClicked: root.openNewForm()
                }
            }
        }

        // View 1: Add / Edit account form
        ColumnLayout {
            visible: root.showingForm
            Layout.fillWidth: true
            spacing: 14

            GridLayout {
                Layout.fillWidth: true
                columns: root.width < 460 ? 1 : 2
                columnSpacing: 14
                rowSpacing: 12

                AppTextField {
                    id: displayNameField
                    objectName: "accountDisplayNameField"
                    Layout.fillWidth: true
                    label: qsTr("Display name")
                    navDown: usernameField.focusTarget
                }
                AppTextField {
                    id: usernameField
                    objectName: "accountUsernameField"
                    Layout.fillWidth: true
                    label: qsTr("Extension / Username")
                    navUp: displayNameField.focusTarget
                    navDown: domainField.focusTarget
                }
                AppTextField {
                    id: domainField
                    objectName: "accountDomainField"
                    Layout.fillWidth: true
                    label: qsTr("SIP server / Domain")
                    navUp: usernameField.focusTarget
                    navDown: passwordField.focusTarget
                }
                AppTextField {
                    id: passwordField
                    objectName: "accountPasswordField"
                    Layout.fillWidth: true
                    label: qsTr("Password (stored in keyring)")
                    echoMode: TextInput.Password
                    navUp: domainField.focusTarget
                    navDown: transportBox.focusTarget
                }

                AppSelect {
                    id: transportBox
                    Layout.fillWidth: true
                    label: "UDP / TCP / TLS"
                    options: ["UDP", "TCP", "TLS"]
                    navUp: passwordField.focusTarget
                    navDown: portField.focusTarget
                    onActivated: idx => {
                        if (portField.text === "5060" || portField.text === "5061")
                            portField.text = idx === 2 ? "5061" : "5060"
                    }
                }

                AppTextField {
                    id: portField
                    Layout.fillWidth: true
                    label: qsTr("Port")
                    text: "5060"
                    navUp: transportBox.focusTarget
                    navDown: proxyField.focusTarget
                }

                AppTextField {
                    id: proxyField
                    Layout.fillWidth: true
                    label: qsTr("Outbound proxy (optional)")
                    navUp: portField.focusTarget
                    navDown: srtpBox.focusTarget
                }

                AppSelect {
                    id: srtpBox
                    Layout.fillWidth: true
                    label: "SRTP"
                    options: [qsTr("SRTP disabled"), qsTr("SRTP optional"), qsTr("SRTP mandatory")]
                    currentIndex: 0
                    navUp: proxyField.focusTarget
                    navDown: autoRegCheck
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 10

                CheckBox {
                    id: autoRegCheck
                    text: qsTr("Register automatically")
                    checked: true
                    Layout.fillWidth: true
                    KeyNavigation.up: srtpBox.focusTarget
                    KeyNavigation.down: saveAccountButton.enabled ? saveAccountButton : cancelButton
                }
                AppButton {
                    id: cancelButton
                    KeyNavigation.up: autoRegCheck
                    KeyNavigation.right: saveAccountButton
                    text: qsTr("Cancel")
                    ghost: true
                    implicitHeight: 38
                    onClicked: root.showingForm = false
                }
                AppButton {
                    id: saveAccountButton
                    objectName: "saveAccountButton"
                    KeyNavigation.up: autoRegCheck
                    KeyNavigation.left: cancelButton
                    primary: true
                    implicitHeight: 38
                    enabled: usernameField.text.trim() !== "" && domainField.text.trim() !== ""
                    text: root.editingId === "" ? qsTr("Add account") : qsTr("Save account")
                    onClicked: {
                        const transports = ["udp", "tcp", "tls"]
                        const srtps = ["disabled", "optional", "mandatory"]
                        backend.saveAccount(
                            root.editingId,
                            displayNameField.text,
                            usernameField.text,
                            domainField.text,
                            passwordField.text,
                            transports[transportBox.currentIndex],
                            parseInt(portField.text) || 5060,
                            proxyField.text,
                            "",
                            srtps[srtpBox.currentIndex],
                            autoRegCheck.checked
                        )
                        root.resetForm()
                        root.showingForm = false
                    }
                }
            }
        }
    }
}
