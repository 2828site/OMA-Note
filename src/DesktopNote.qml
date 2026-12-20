import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// One note pinned to the desktop. DesktopNotes creates one of these per pin
// and positions it with layer-shell margins (or a plain window elsewhere).
Window {
    id: noteWindow
    property string noteId
    width: 300
    height: 260
    visible: false
    color: "transparent"
    flags: Qt.Window | Qt.FramelessWindowHint
    title: "OMA Note"

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property color mutedColor: mix(theme.foreground, theme.background, 0.34)
    readonly property color borderColor: mix(theme.background, theme.foreground, 0.24)

    function mix(a, b, amount) {
        return Qt.rgba(a.r + (b.r - a.r) * amount,
                       a.g + (b.g - a.g) * amount,
                       a.b + (b.b - a.b) * amount,
                       1)
    }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: noteWindow.rightToLeft
        LayoutMirroring.childrenInherit: true

        Rectangle {
            id: card
            anchors.fill: parent
            anchors.margins: 3
            color: theme.background
            border.color: noteWindow.borderColor
            border.width: 1
            radius: theme.radius
            clip: true

            Rectangle {
                id: accentStrip
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                height: 3
                color: theme.accent
            }

            Item {
                id: header
                anchors.top: accentStrip.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                height: 38

                // Dragging the header moves the layer-shell surface by its
                // margins; global positions come from the pointer's events.
                MouseArea {
                    id: dragArea
                    anchors.fill: parent
                    acceptedButtons: Qt.LeftButton
                    cursorShape: Qt.SizeAllCursor
                    onPressed: function(mouse) {
                        const point = dragArea.mapToGlobal(mouse.x, mouse.y)
                        desktopNotes.startDrag(noteId, point.x, point.y)
                    }
                    onPositionChanged: function(mouse) {
                        if (pressed) {
                            const point = dragArea.mapToGlobal(mouse.x, mouse.y)
                            desktopNotes.dragTo(noteId, point.x, point.y)
                        }
                    }
                }

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 6
                    spacing: 2

                    Label {
                        Layout.fillWidth: true
                        text: "OMA Note"
                        font.pixelSize: Math.max(10, theme.textSize - 2)
                        font.bold: true
                        color: noteWindow.mutedColor
                        horizontalAlignment: Text.AlignLeft
                        elide: Text.ElideRight
                    }
                    Button {
                        id: openButton
                        objectName: "desktopOpenButton"
                        Layout.preferredHeight: 28
                        leftPadding: 8
                        rightPadding: 8
                        topPadding: 2
                        bottomPadding: 2
                        text: qsTr("Open")
                        flat: true
                        Material.roundedScale: theme.radius
                        font.pixelSize: Math.max(10, theme.textSize - 1)
                        focusPolicy: Qt.NoFocus
                        onClicked: desktopNotes.openInMain(noteId)
                        contentItem: Label {
                            text: openButton.text
                            font: openButton.font
                            color: openButton.hovered ? theme.accent : noteWindow.mutedColor
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                    Button {
                        id: closeButton
                        objectName: "desktopCloseButton"
                        Layout.preferredWidth: 30
                        Layout.preferredHeight: 28
                        padding: 0
                        text: "×"
                        flat: true
                        Material.roundedScale: theme.radius
                        font.pixelSize: theme.textSize + 1
                        focusPolicy: Qt.NoFocus
                        onClicked: desktopNotes.unpin(noteId)
                        ToolTip.visible: closeButton.hovered
                        ToolTip.delay: 500
                        ToolTip.text: qsTr("Remove from desktop")
                        contentItem: Label {
                            text: closeButton.text
                            font: closeButton.font
                            color: closeButton.hovered ? theme.colors.red : noteWindow.mutedColor
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                }
            }

            Rectangle {
                id: divider
                anchors.top: header.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                height: 1
                color: noteWindow.borderColor
            }

            Item {
                anchors.top: divider.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom

                Label {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.leftMargin: 14
                    anchors.rightMargin: 14
                    anchors.topMargin: 10
                    visible: editor.length === 0
                    text: qsTr("Start typing…")
                    font.pixelSize: theme.textSize + 1
                    color: noteWindow.mutedColor
                }

                Flickable {
                    id: flick
                    anchors.fill: parent
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    contentWidth: width
                    contentHeight: editor.implicitHeight
                    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                    TextArea.flickable: TextArea {
                        id: editor
                        objectName: "desktopEditor"
                        width: flick.width
                        textFormat: TextEdit.PlainText
                        wrapMode: TextEdit.Wrap
                        selectByMouse: true
                        persistentSelection: true
                        font.pixelSize: theme.textSize + 1
                        color: theme.foreground
                        selectionColor: noteWindow.mix(theme.background, theme.accent, 0.38)
                        selectedTextColor: theme.foreground
                        leftPadding: 14
                        rightPadding: 14
                        topPadding: 8
                        bottomPadding: 22
                        background: Rectangle { color: "transparent" }

                        Component.onCompleted: {
                            backend.attachNoteEditor(editor, noteId)
                            editor.cursorPosition = 0
                        }
                    }
                }
            }

            MouseArea {
                id: resizeArea
                objectName: "desktopResizeArea"
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                width: 18
                height: 18
                acceptedButtons: Qt.LeftButton
                cursorShape: Qt.SizeFDiagCursor
                // The grip stays in the physical bottom-right corner, even in
                // right-to-left languages.
                LayoutMirroring.enabled: false
                onPressed: function(mouse) {
                    const point = resizeArea.mapToGlobal(mouse.x, mouse.y)
                    desktopNotes.startResize(noteId, point.x, point.y)
                }
                onPositionChanged: function(mouse) {
                    if (pressed) {
                        const point = resizeArea.mapToGlobal(mouse.x, mouse.y)
                        desktopNotes.resizeTo(noteId, point.x, point.y)
                    }
                }

                Label {
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    anchors.rightMargin: 3
                    anchors.bottomMargin: 1
                    text: "◢"
                    font.pixelSize: 10
                    color: noteWindow.mutedColor
                    opacity: 0.55
                }
            }
        }
    }
}
