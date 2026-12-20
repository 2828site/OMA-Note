import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// One transparent, full-screen layer-shell surface per monitor that has
// pinned notes. DesktopNotes sets an input mask covering only the note cards,
// so clicks elsewhere on the desktop pass through. Because this surface never
// moves, pointer grabs, dragging and resizing stay smooth; only the cards move
// inside it.
Window {
    id: canvas
    property string screenKey
    width: 800
    height: 600
    visible: false
    color: "transparent"
    flags: Qt.Window | Qt.FramelessWindowHint
    title: "OMA Note"

    readonly property var noteList: desktopNotes !== null ? (desktopNotes.notesByScreen[screenKey] || []) : []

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

    // Called from C++ on every mouse press, before the click reaches the
    // editor or a button, so whichever card was pressed comes to the front.
    function raiseCardAt(px, py) {
        const target = surface.childAt(px, py)
        if (target && typeof target.bringToFront === "function")
            target.bringToFront()
    }

    Item {
        id: surface
        anchors.fill: parent
        LayoutMirroring.enabled: canvas.rightToLeft
        LayoutMirroring.childrenInherit: true
        // The last desktop note the person clicked or dragged gets the next
        // number and so sits above the others while they overlap.
        property int topZ: 0

        Repeater {
            model: canvas.noteList

            delegate: Item {
                id: cardHost
                required property var modelData
                objectName: "desktopCard"
                x: modelData.x
                y: modelData.y
                width: modelData.width
                height: modelData.height

                function bringToFront() {
                    surface.topZ += 1
                    cardHost.z = surface.topZ
                }

                Component.onCompleted: bringToFront()

                // Saves the card's current place while it is being moved or
                // resized; commit updates the input mask and writes right away.
                function persist(commit) {
                    desktopNotes.updateGeometry(cardHost.modelData.id,
                                                Math.round(cardHost.x), Math.round(cardHost.y),
                                                Math.round(cardHost.width), Math.round(cardHost.height),
                                                commit)
                }

                Rectangle {
                    id: card
                    anchors.fill: parent
                    color: theme.background
                    border.color: canvas.borderColor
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

                        MouseArea {
                            id: dragArea
                            objectName: "desktopDragArea"
                            anchors.fill: parent
                            acceptedButtons: Qt.LeftButton
                            cursorShape: Qt.SizeAllCursor
                            property real pressX: 0
                            property real pressY: 0
                            property real startX: 0
                            property real startY: 0

                            onPressed: function(mouse) {
                                const point = dragArea.mapToItem(surface, mouse.x, mouse.y)
                                pressX = point.x
                                pressY = point.y
                                startX = cardHost.x
                                startY = cardHost.y
                            }
                            onPositionChanged: function(mouse) {
                                if (!pressed)
                                    return
                                const point = dragArea.mapToItem(surface, mouse.x, mouse.y)
                                cardHost.x = Math.max(0, Math.min(surface.width - cardHost.width,
                                                                 startX + point.x - pressX))
                                cardHost.y = Math.max(0, Math.min(surface.height - cardHost.height,
                                                                 startY + point.y - pressY))
                                cardHost.persist(false)
                            }
                            onReleased: cardHost.persist(true)
                            onCanceled: cardHost.persist(true)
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
                                color: canvas.mutedColor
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
                                onClicked: desktopNotes.openInMain(cardHost.modelData.id)
                                contentItem: Label {
                                    text: openButton.text
                                    font: openButton.font
                                    color: openButton.hovered ? theme.accent : canvas.mutedColor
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
                                onClicked: desktopNotes.unpin(cardHost.modelData.id)
                                ToolTip.visible: closeButton.hovered
                                ToolTip.delay: 500
                                ToolTip.text: qsTr("Remove from desktop")
                                contentItem: Label {
                                    text: closeButton.text
                                    font: closeButton.font
                                    color: closeButton.hovered ? theme.colors.red : canvas.mutedColor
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
                        color: canvas.borderColor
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
                            color: canvas.mutedColor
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
                                selectionColor: canvas.mix(theme.background, theme.accent, 0.38)
                                selectedTextColor: theme.foreground
                                leftPadding: 14
                                rightPadding: 14
                                topPadding: 8
                                bottomPadding: 22
                                background: Rectangle { color: "transparent" }

                                Component.onCompleted: {
                                    backend.attachNoteEditor(editor, cardHost.modelData.id)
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
                        // The grip stays in the physical bottom-right corner,
                        // even in right-to-left languages.
                        LayoutMirroring.enabled: false
                        property real pressX: 0
                        property real pressY: 0
                        property real startWidth: 0
                        property real startHeight: 0

                        onPressed: function(mouse) {
                            const point = resizeArea.mapToItem(surface, mouse.x, mouse.y)
                            pressX = point.x
                            pressY = point.y
                            startWidth = cardHost.width
                            startHeight = cardHost.height
                        }
                        onPositionChanged: function(mouse) {
                            if (!pressed)
                                return
                            const point = resizeArea.mapToItem(surface, mouse.x, mouse.y)
                            cardHost.width = Math.max(220, Math.min(900, Math.min(surface.width - cardHost.x,
                                                                                    startWidth + point.x - pressX)))
                            cardHost.height = Math.max(160, Math.min(900, Math.min(surface.height - cardHost.y,
                                                                                     startHeight + point.y - pressY)))
                            cardHost.persist(false)
                        }
                        onReleased: cardHost.persist(true)
                        onCanceled: cardHost.persist(true)

                        Label {
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            anchors.rightMargin: 3
                            anchors.bottomMargin: 1
                            text: "◢"
                            font.pixelSize: 10
                            color: canvas.mutedColor
                            opacity: 0.55
                        }
                    }
                }
            }
        }
    }
}
