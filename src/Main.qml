import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1040
    height: 720
    minimumWidth: 720
    minimumHeight: 480
    visible: true
    title: backend.currentTitle.length > 0 ? backend.currentTitle + " — OMA Note" : "OMA Note"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property color mutedColor: mix(theme.foreground, theme.background, 0.34)
    readonly property color sidebarColor: mix(theme.background, theme.foreground, theme.light ? 0.035 : 0.05)
    readonly property color hoverColor: mix(theme.background, theme.foreground, 0.07)
    readonly property color borderColor: mix(theme.background, theme.foreground, 0.14)
    // Tint the accent into the surface so the selected title keeps its
    // foreground contrast, even where a theme's selection color equals a light accent.
    readonly property color selectionColor: mix(theme.background, theme.accent, 0.3)
    readonly property bool dialogOpen: deleteDialog.opened || closeDialog.opened
    readonly property bool modalOpen: help.opened || dialogOpen
    readonly property bool currentPinned: backend.currentId.length > 0 && desktopNotes !== null
                                          && desktopNotes.pinnedIds.indexOf(backend.currentId) >= 0
    property bool closingForced: false
    property bool quitAfterClose: false

    Component.onCompleted: desktopNotes.setMainWindow(win)

    function mix(a, b, amount) {
        return Qt.rgba(a.r + (b.r - a.r) * amount,
                       a.g + (b.g - a.g) * amount,
                       a.b + (b.b - a.b) * amount,
                       1)
    }

    function noteDateLabel(milliseconds) {
        const date = new Date(milliseconds)
        const now = new Date()
        // Reading the language makes the label re-render on a live switch.
        return translator.language !== "" && date.getFullYear() === now.getFullYear()
            ? date.toLocaleDateString(Qt.locale(), Locale.ShortFormat)
            : date.toLocaleDateString(Qt.locale(), Locale.LongFormat)
    }

    function problemMessage() {
        const name = backend.currentTitle.length > 0 ? backend.currentTitle : qsTr("Untitled")
        if (backend.problem === "save")
            return qsTr("Couldn't save “%1”: %2").arg(name).arg(backend.problemDetail)
        if (backend.problem === "delete")
            return qsTr("Couldn't delete “%1”: %2").arg(name).arg(backend.problemDetail)
        if (backend.problem === "read")
            return qsTr("Some notes couldn't be read: %1").arg(backend.problemDetail)
        return backend.problemDetail
    }

    function focusEditor() {
        editor.forceActiveFocus()
    }

    function clearSearch() {
        backend.query = ""
        win.focusEditor()
    }

    // Brings the main window forward, from a desktop note's Open button or a
    // second launch of the app, and shows that note when one is named.
    function showWindow(noteId) {
        win.closingForced = false
        win.quitAfterClose = false
        win.show()
        // The offscreen test platform has no raise or activation; real
        // desktops do.
        if (Qt.platform.pluginName !== "offscreen") {
            win.raise()
            win.requestActivate()
        }
        if (noteId.length > 0)
            backend.selectNoteById(noteId)
        Qt.callLater(win.focusEditor)
    }

    function closeWindow() {
        win.quitAfterClose = false
        win.close()
    }

    function quitApp() {
        win.quitAfterClose = true
        if (!backend.flush()) {
            closeDialog.open()
            return
        }
        win.finishQuit()
    }

    function finishQuit() {
        win.closingForced = true
        desktopNotes.prepareToQuit()
        win.close()
        Qt.quit()
    }

    function toggleDesktop() {
        if (!backend.hasNote)
            return
        desktopNotes.toggle(backend.currentId)
        win.focusEditor()
    }

    onClosing: function(close) {
        if (win.closingForced)
            return
        if (!backend.flush()) {
            close.accepted = false
            closeDialog.open()
        }
    }

    Shortcut {
        sequence: "Ctrl+N"
        enabled: !win.modalOpen
        onActivated: {
            backend.createNote()
            win.focusEditor()
        }
    }
    Shortcut {
        sequence: "Ctrl+F"
        enabled: !win.modalOpen
        onActivated: {
            searchField.forceActiveFocus()
            searchField.selectAll()
        }
    }
    Shortcut {
        sequence: "Alt+Up"
        enabled: !win.modalOpen && backend.notes.length > 0
        onActivated: backend.selectRelative(-1)
    }
    Shortcut {
        sequence: "Alt+Down"
        enabled: !win.modalOpen && backend.notes.length > 0
        onActivated: backend.selectRelative(1)
    }
    Shortcut {
        sequence: "Ctrl+S"
        enabled: !win.modalOpen
        onActivated: backend.flush()
    }
    Shortcut {
        sequence: "Ctrl+Shift+Delete"
        enabled: !win.modalOpen && backend.hasNote
        onActivated: deleteDialog.open()
    }
    Shortcut {
        sequence: "Ctrl+D"
        enabled: !win.modalOpen && backend.hasNote
        onActivated: win.toggleDesktop()
    }
    Shortcut {
        sequence: "F1"
        enabled: !win.dialogOpen
        onActivated: help.opened ? help.close() : help.open()
    }
    Shortcut {
        sequence: "Ctrl+?"
        enabled: !win.dialogOpen
        onActivated: help.opened ? help.close() : help.open()
    }
    Shortcut {
        sequence: "Ctrl+W"
        enabled: !win.modalOpen
        onActivated: win.closeWindow()
    }
    Shortcut {
        sequence: "Ctrl+Q"
        enabled: !win.modalOpen
        onActivated: win.quitApp()
    }

    Connections {
        target: backend
        function onNoteLoaded() {
            editor.cursorPosition = editor.length
        }
    }

    Connections {
        target: desktopNotes
        function onOpenRequested(noteId) {
            win.showWindow(noteId)
        }
    }

    // Right-to-left languages mirror the window; the Translator sets the
    // application's layout direction.
    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        RowLayout {
            anchors.fill: parent
            spacing: 0

            // Sidebar: new note, search, and the note list.
            Rectangle {
                Layout.preferredWidth: Math.max(288, Math.min(340, win.width * 0.31))
                Layout.fillHeight: true
                color: win.sidebarColor

                ColumnLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 18
                    anchors.rightMargin: 12
                    anchors.topMargin: 16
                    anchors.bottomMargin: 14
                    spacing: 12

                    RowLayout {
                        Layout.fillWidth: true
                        Layout.rightMargin: 6
                        spacing: 10

                        Label {
                            Layout.fillWidth: true
                            text: "OMA Note"
                            font.pixelSize: theme.textSize + 8
                            font.bold: true
                            color: theme.foreground
                            elide: Text.ElideRight
                        }
                        Label {
                            text: qsTr("%Ln notes", "", backend.totalCount)
                            font.pixelSize: Math.max(10, theme.textSize - 1)
                            color: win.mutedColor
                            Layout.alignment: Qt.AlignBaseline
                        }
                    }

                    Button {
                        id: newButton
                        objectName: "newButton"
                        Layout.fillWidth: true
                        Layout.rightMargin: 6
                        Layout.preferredHeight: Math.max(38, theme.textSize + 24)
                        text: qsTr("New note")
                        highlighted: true
                        Material.roundedScale: theme.radius
                        font.pixelSize: theme.textSize
                        focusPolicy: Qt.NoFocus
                        onClicked: {
                            backend.createNote()
                            win.focusEditor()
                        }
                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                        contentItem: Label {
                            text: newButton.text
                            font: newButton.font
                            color: theme.accentForeground
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                            elide: Text.ElideRight
                        }
                    }

                    TextField {
                        id: searchField
                        objectName: "searchField"
                        Layout.fillWidth: true
                        Layout.rightMargin: 6
                        Layout.preferredHeight: Math.max(40, theme.textSize + 26)
                        Material.roundedScale: theme.radius
                        font.pixelSize: theme.textSize
                        placeholderText: qsTr("Search notes")
                        placeholderTextColor: win.mutedColor
                        color: theme.foreground
                        selectByMouse: true
                        text: backend.query
                        onTextEdited: backend.query = text
                        onAccepted: win.focusEditor()
                        Keys.onEscapePressed: function(event) {
                            event.accepted = true
                            if (backend.query.length > 0) {
                                backend.query = ""
                                Qt.callLater(win.focusEditor)
                            } else {
                                win.focusEditor()
                            }
                        }
                    }

                    ListView {
                        id: noteList
                        objectName: "noteList"
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.rightMargin: 2
                        visible: backend.notes.length > 0
                        clip: true
                        spacing: 2
                        model: backend.notes
                        currentIndex: backend.currentIndex
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                        delegate: Rectangle {
                            id: row
                            required property int index
                            required property var modelData
                            readonly property bool current: ListView.isCurrentItem
                            objectName: "noteRow"
                            width: ListView.view.width
                            height: Math.max(70, Math.round(theme.textSize * 5.4))
                            radius: Math.min(6, theme.radius)
                            color: current ? win.selectionColor : (rowHover.hovered ? win.hoverColor : "transparent")

                            HoverHandler { id: rowHover }

                            ColumnLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 12
                                anchors.rightMargin: 12
                                anchors.topMargin: 10
                                anchors.bottomMargin: 10
                                spacing: 3

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 8

                                    Label {
                                        Layout.fillWidth: true
                                        text: row.modelData.title.length > 0 ? row.modelData.title : qsTr("Untitled")
                                        font.pixelSize: theme.textSize + 1
                                        font.bold: true
                                        color: theme.foreground
                                        elide: Text.ElideRight
                                    }
                                    Rectangle {
                                        objectName: "pinnedDot"
                                        visible: desktopNotes !== null && desktopNotes.pinnedIds.indexOf(row.modelData.id) >= 0
                                        Layout.preferredWidth: 6
                                        Layout.preferredHeight: 6
                                        Layout.alignment: Qt.AlignVCenter
                                        radius: 3
                                        color: theme.accent
                                    }
                                    Label {
                                        text: win.noteDateLabel(row.modelData.modified)
                                        font.pixelSize: Math.max(10, theme.textSize - 1)
                                        color: win.mutedColor
                                    }
                                }
                                Label {
                                    Layout.fillWidth: true
                                    visible: text.length > 0
                                    text: row.modelData.preview
                                    font.pixelSize: theme.textSize
                                    color: win.mutedColor
                                    elide: Text.ElideRight
                                }
                            }

                            MouseArea {
                                anchors.fill: parent
                                acceptedButtons: Qt.LeftButton
                                onClicked: {
                                    backend.selectNote(row.index)
                                    win.focusEditor()
                                }
                            }
                        }
                    }

                    Label {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.rightMargin: 6
                        visible: backend.notes.length === 0
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        wrapMode: Text.Wrap
                        text: backend.query.length > 0 ? qsTr("No notes match") : qsTr("No notes yet")
                        font.pixelSize: theme.textSize
                        color: win.mutedColor
                    }

                    Label {
                        Layout.fillWidth: true
                        Layout.rightMargin: 6
                        horizontalAlignment: Text.AlignHCenter
                        text: qsTr("F1 for shortcuts")
                        font.pixelSize: Math.max(10, theme.textSize - 1)
                        color: win.mutedColor

                        MouseArea {
                            anchors.fill: parent
                            acceptedButtons: Qt.LeftButton
                            onClicked: help.open()
                        }
                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                    }
                }

                Rectangle {
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    anchors.right: parent.right
                    width: 1
                    color: win.borderColor
                }
            }

            // The editor: a status line and Delete above the note itself.
            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: theme.background
                clip: true

                ColumnLayout {
                    anchors.fill: parent
                    spacing: 0

                    // A failed save, delete, or read says so here until dismissed.
                    Rectangle {
                        visible: backend.problem.length > 0
                        Layout.fillWidth: true
                        Layout.preferredHeight: banner.implicitHeight + 20
                        color: win.mix(theme.colors.red, theme.background, 0.82)

                        RowLayout {
                            id: banner
                            objectName: "problemBanner"
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.leftMargin: 28
                            anchors.rightMargin: 24
                            spacing: 12

                            Label {
                                objectName: "problemLabel"
                                Layout.fillWidth: true
                                text: win.problemMessage()
                                wrapMode: Text.Wrap
                                font.pixelSize: theme.textSize
                                color: theme.foreground
                            }
                            Button {
                                id: dismissButton
                                objectName: "dismissButton"
                                text: qsTr("Dismiss")
                                flat: true
                                Material.roundedScale: theme.radius
                                font.pixelSize: theme.textSize
                                onClicked: backend.dismissProblem()
                            }
                        }
                    }

                    Item {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 54

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 40
                            anchors.rightMargin: 28
                            spacing: 12

                            Label {
                                objectName: "statusLabel"
                                text: backend.hasNote ? (backend.pending ? qsTr("Saving…") : qsTr("Saved")) : ""
                                font.pixelSize: Math.max(10, theme.textSize - 1)
                                color: win.mutedColor
                            }
                            Item { Layout.fillWidth: true }
                            Button {
                                id: desktopButton
                                objectName: "desktopButton"
                                visible: backend.hasNote
                                Material.roundedScale: theme.radius
                                font.pixelSize: theme.textSize
                                flat: true
                                text: win.currentPinned ? qsTr("On desktop") : qsTr("Put on desktop")
                                focusPolicy: Qt.NoFocus
                                onClicked: win.toggleDesktop()
                                contentItem: Label {
                                    text: desktopButton.text
                                    font: desktopButton.font
                                    color: desktopButton.hovered || win.currentPinned ? theme.accent : win.mutedColor
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                }
                            }
                            Button {
                                id: deleteButton
                                objectName: "deleteButton"
                                visible: backend.hasNote
                                text: qsTr("Delete")
                                flat: true
                                Material.roundedScale: theme.radius
                                font.pixelSize: theme.textSize
                                focusPolicy: Qt.NoFocus
                                onClicked: deleteDialog.open()
                                contentItem: Label {
                                    text: deleteButton.text
                                    font: deleteButton.font
                                    color: deleteButton.hovered ? theme.colors.red : win.mutedColor
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                }
                            }
                        }
                    }

                    Item {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        visible: backend.hasNote

                        Label {
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.leftMargin: 40
                            anchors.rightMargin: 24
                            anchors.topMargin: 12
                            visible: editor.length === 0
                            text: qsTr("Start typing…")
                            font.pixelSize: theme.textSize + 3
                            color: win.mutedColor
                        }

                        Flickable {
                            id: editorFlick
                            objectName: "editorFlick"
                            anchors.fill: parent
                            clip: true
                            boundsBehavior: Flickable.StopAtBounds
                            contentWidth: width
                            contentHeight: editor.implicitHeight
                            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                            TextArea.flickable: TextArea {
                                id: editor
                                objectName: "editor"
                                width: editorFlick.width
                                textFormat: TextEdit.PlainText
                                wrapMode: TextEdit.Wrap
                                selectByMouse: true
                                persistentSelection: true
                                font.pixelSize: theme.textSize + 3
                                color: theme.foreground
                                selectionColor: win.mix(theme.background, theme.accent, 0.38)
                                selectedTextColor: theme.foreground
                                leftPadding: 40
                                rightPadding: 24
                                topPadding: 6
                                bottomPadding: 40
                                background: Rectangle { color: "transparent" }

                                Component.onCompleted: {
                                    backend.attachEditor(editor)
                                    editor.cursorPosition = editor.length
                                    editor.forceActiveFocus()
                                }
                            }
                        }
                    }

                    Item {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        visible: !backend.hasNote

                        ColumnLayout {
                            anchors.centerIn: parent
                            spacing: 16

                            Label {
                                Layout.alignment: Qt.AlignHCenter
                                text: qsTr("No notes match your search.")
                                font.pixelSize: theme.textSize + 4
                                color: theme.foreground
                            }
                            Button {
                                id: clearButton
                                objectName: "clearButton"
                                Layout.alignment: Qt.AlignHCenter
                                text: qsTr("Clear search")
                                highlighted: true
                                Material.roundedScale: theme.radius
                                font.pixelSize: theme.textSize
                                focusPolicy: Qt.NoFocus
                                onClicked: win.clearSearch()
                                HoverHandler { cursorShape: Qt.PointingHandCursor }
                                contentItem: Label {
                                    text: clearButton.text
                                    font: clearButton.font
                                    color: theme.accentForeground
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 24
        onClosed: win.focusEditor()
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }

        contentItem: ColumnLayout {
            id: helpContent
            spacing: 12
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                Layout.bottomMargin: 4
                text: qsTr("Shortcuts")
                font.pixelSize: theme.textSize + 6
                font.bold: true
                color: theme.foreground
            }

            Repeater {
                model: [
                    { keys: "Ctrl+N", action: qsTr("New note") },
                    { keys: "Ctrl+F", action: qsTr("Search notes") },
                    { keys: "Alt+Up", action: qsTr("Previous note") },
                    { keys: "Alt+Down", action: qsTr("Next note") },
                    { keys: "Ctrl+S", action: qsTr("Save now") },
                    { keys: "Ctrl+Z", action: qsTr("Undo") },
                    { keys: "Ctrl+Shift+Z", action: qsTr("Redo") },
                    { keys: "Ctrl+Shift+Delete", action: qsTr("Delete note") },
                    { keys: "Ctrl+D", action: qsTr("Put on desktop or remove") },
                    { keys: "F1 / Ctrl+?", action: qsTr("Show or hide shortcuts") },
                    { keys: "Ctrl+W", action: qsTr("Close the window") },
                    { keys: "Ctrl+Q", action: qsTr("Quit OMA Note") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 20

                    Label {
                        Layout.preferredWidth: Math.round(150 * theme.textSize / 12)
                        text: modelData.keys
                        font.family: "monospace"
                        font.pixelSize: theme.textSize
                        font.bold: true
                        color: theme.accent
                    }
                    Label {
                        Layout.fillWidth: true
                        text: modelData.action
                        wrapMode: Text.Wrap
                        font.pixelSize: theme.textSize
                        color: theme.foreground
                    }
                }
            }
        }
    }

    Dialog {
        id: deleteDialog
        objectName: "deleteDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        padding: 24
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        onOpened: cancelDeleteButton.forceActiveFocus()
        onClosed: win.focusEditor()

        contentItem: ColumnLayout {
            spacing: 14
            implicitWidth: Math.min(win.width - 96, 380)
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                Layout.fillWidth: true
                text: qsTr("Delete note?")
                wrapMode: Text.Wrap
                font.pixelSize: theme.textSize + 4
                font.bold: true
                color: theme.foreground
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("“%1” will be deleted. This can't be undone.")
                          .arg(backend.currentTitle.length > 0 ? backend.currentTitle : qsTr("Untitled"))
                wrapMode: Text.Wrap
                font.pixelSize: theme.textSize
                color: win.mutedColor
            }
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 6
                spacing: 8

                Item { Layout.fillWidth: true }
                Button {
                    id: cancelDeleteButton
                    objectName: "cancelDeleteButton"
                    text: qsTr("Cancel")
                    flat: true
                    Material.roundedScale: theme.radius
                    font.pixelSize: theme.textSize
                    onClicked: deleteDialog.close()
                }
                Button {
                    id: confirmDeleteButton
                    objectName: "confirmDeleteButton"
                    text: qsTr("Delete")
                    highlighted: true
                    Material.roundedScale: theme.radius
                    font.pixelSize: theme.textSize
                    onClicked: {
                        deleteDialog.close()
                        backend.deleteCurrent()
                        win.focusEditor()
                    }
                    contentItem: Label {
                        text: confirmDeleteButton.text
                        font: confirmDeleteButton.font
                        color: theme.accentForeground
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }
    }

    Dialog {
        id: closeDialog
        objectName: "closeDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        padding: 24
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        onOpened: keepEditingButton.forceActiveFocus()
        onClosed: {
            if (!win.closingForced) {
                win.quitAfterClose = false
                win.focusEditor()
            }
        }

        contentItem: ColumnLayout {
            spacing: 14
            implicitWidth: Math.min(win.width - 96, 380)
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                Layout.fillWidth: true
                text: qsTr("Close without saving?")
                wrapMode: Text.Wrap
                font.pixelSize: theme.textSize + 4
                font.bold: true
                color: theme.foreground
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("OMA Note couldn't save your changes. If you close now, they'll be lost.")
                wrapMode: Text.Wrap
                font.pixelSize: theme.textSize
                color: win.mutedColor
            }
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 6
                spacing: 8

                Item { Layout.fillWidth: true }
                Button {
                    id: keepEditingButton
                    objectName: "keepEditingButton"
                    text: qsTr("Keep editing")
                    flat: true
                    Material.roundedScale: theme.radius
                    font.pixelSize: theme.textSize
                    onClicked: closeDialog.close()
                }
                Button {
                    id: closeAnywayButton
                    objectName: "closeAnywayButton"
                    text: qsTr("Close anyway")
                    highlighted: true
                    Material.roundedScale: theme.radius
                    font.pixelSize: theme.textSize
                    onClicked: {
                        win.closingForced = true
                        closeDialog.close()
                        if (win.quitAfterClose)
                            win.finishQuit()
                        else
                            win.close()
                    }
                    contentItem: Label {
                        text: closeAnywayButton.text
                        font: closeAnywayButton.font
                        color: theme.accentForeground
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }
    }
}
