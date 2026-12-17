import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Labeled text input in Omarchy's minimal style: explicit label above the
// field (never a clipped floating placeholder) and a crisp accent focus ring.
ColumnLayout {
    id: root

    property string label: ""
    property alias text: input.text
    property string placeholderText: ""
    property alias echoMode: input.echoMode
    property alias focusTarget: input
    property Item navUp: null
    property Item navDown: null

    signal accepted()

    function forceInputFocus() {
        input.forceActiveFocus()
    }

    spacing: 5

    Label {
        visible: root.label !== ""
        text: root.label
        font.pixelSize: 12
        font.weight: Font.Medium
        color: theme.colors.muted || Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.68)
        elide: Text.ElideRight
        Layout.fillWidth: true
    }

    Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: 38
        radius: Math.min(4, theme.radius + 1)
        color: theme.background
        border.color: input.activeFocus
            ? theme.accent
            : Qt.rgba(theme.background.r + (theme.foreground.r - theme.background.r) * 0.22,
                      theme.background.g + (theme.foreground.g - theme.background.g) * 0.22,
                      theme.background.b + (theme.foreground.b - theme.background.b) * 0.22,
                      1.0)
        border.width: input.activeFocus ? 1.5 : 1

        // The whole box reads as a text field: I-beam cursor, and a click on
        // its padding focuses the input too.
        HoverHandler {
            cursorShape: Qt.IBeamCursor
        }
        TapHandler {
            onTapped: input.forceActiveFocus(Qt.MouseFocusReason)
        }

        TextInput {
            id: input
            anchors.fill: parent
            anchors.leftMargin: 11
            anchors.rightMargin: 11
            verticalAlignment: TextInput.AlignVCenter
            color: theme.foreground
            selectionColor: theme.accent
            selectedTextColor: theme.accentForeground
            font.pixelSize: 13
            clip: true
            activeFocusOnTab: true
            selectByMouse: true
            KeyNavigation.up: root.navUp
            KeyNavigation.down: root.navDown
            onAccepted: root.accepted()

            Label {
                anchors.fill: parent
                verticalAlignment: Text.AlignVCenter
                visible: input.text === "" && root.placeholderText !== ""
                text: root.placeholderText
                color: theme.colors.muted || Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.45)
                font.pixelSize: 13
                elide: Text.ElideRight
            }
        }
    }
}
