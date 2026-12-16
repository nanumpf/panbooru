import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Panbooru

// Settings (UI Decisions section 14): one scrolling page with a compact sticky section nav.
// Preferences save automatically; credentials save only after a successful Validate.
Item {
    id: page
    property var params: ({})

    readonly property var sections: [
        { id: "appearance", label: qsTr("Appearance") },
        { id: "gallery", label: qsTr("Gallery") },
        { id: "viewer", label: qsTr("Viewer") },
        { id: "playback", label: qsTr("Playback") },
        { id: "downloads", label: qsTr("Downloads") },
        { id: "blacklist", label: qsTr("Blacklist") },
        { id: "workspaces", label: qsTr("Workspaces") },
        { id: "backup", label: qsTr("Backup") },
        { id: "shortcuts", label: qsTr("Keyboard shortcuts") },
        { id: "gelbooru", label: qsTr("Gelbooru connection") }
    ]
    property string activeSection: "appearance"
    property string jumpTarget: ""
    property bool savedFlash: false
    property string prefError: ""

    // Settings search: every word of the query must appear in a row's label/hint (or the
    // section's title/keywords, which then shows the whole section).
    property string query: ""
    readonly property var queryWords: query.trim().toLowerCase().split(/\s+/).filter(w => w.length > 0)
    readonly property bool searching: queryWords.length > 0
    function matches(text) {
        if (!searching) return true;
        const t = String(text || "").toLowerCase();
        return queryWords.every(w => t.indexOf(w) >= 0);
    }
    function sectionShown(id) {
        const item = sectionItem(id);
        return !item || item.visible;
    }
    readonly property bool anyShown: {
        queryWords;
        for (let i = 0; i < sectionColumn.children.length; ++i)
            if (sectionColumn.children[i].sectionId !== undefined && sectionColumn.children[i].visible)
                return true;
        return false;
    }
    onQueryChanged: {
        flick.contentY = 0;
        Qt.callLater(page.updateActive);
    }

    function flashSaved() {
        prefError = "";
        savedFlash = true;
        savedTimer.restart();
    }
    Timer { id: savedTimer; interval: 1600; onTriggered: page.savedFlash = false }

    function sectionItem(id) {
        for (let i = 0; i < sectionColumn.children.length; ++i) {
            const c = sectionColumn.children[i];
            if (c.sectionId === id) return c;
        }
        return null;
    }

    function updateActive() {
        if (jumpTarget !== "") return;
        const y = flick.contentY + 80;
        const shown = sections.filter(s => sectionShown(s.id));
        if (shown.length === 0) return;
        let current = shown[0].id;
        for (const s of shown) {
            const item = sectionItem(s.id);
            if (item && item.y <= y) current = s.id;
        }
        if (flick.contentY + flick.height >= flick.contentHeight - 4)
            current = shown[shown.length - 1].id;
        activeSection = current;
    }

    function jumpTo(id, attempt) {
        const item = sectionItem(id);
        if (!item) return;
        // Opened straight onto a section (at start-up): wait until the sections are laid out.
        if (item.y <= 0 && id !== sections[0].id && (attempt || 0) < 20) {
            jumpRetry.target = id;
            jumpRetry.attempt = (attempt || 0) + 1;
            jumpRetry.restart();
            return;
        }
        jumpTarget = id;
        activeSection = id;
        scrollAnim.to = Math.max(0, Math.min(item.y - 4, flick.contentHeight - flick.height));
        scrollAnim.restart();
    }

    Timer {
        id: jumpRetry
        property string target
        property int attempt
        interval: 50
        onTriggered: page.jumpTo(target, attempt)
    }

    NumberAnimation {
        id: scrollAnim
        target: flick
        property: "contentY"
        duration: 260
        easing.type: Easing.OutCubic
        onFinished: page.jumpTarget = ""
    }

    // ---------- reusable pieces ----------
    component SettingRow: Item {
        id: sr
        property string label
        property string hint
        property string searchText: label + " " + hint
        readonly property bool sectionHit: parent && parent.parent ? parent.parent.titleHit === true : false
        default property alias control: holder.data
        visible: sectionHit || page.matches(searchText)
        Layout.fillWidth: true
        implicitHeight: Math.max(44, textCol.implicitHeight + 16)
        Column {
            id: textCol
            anchors.left: parent.left
            anchors.right: holder.left
            anchors.rightMargin: 16
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2
            Text { textFormat: Text.PlainText; width: parent.width; text: sr.label; color: Theme.text; font.pixelSize: Theme.fontSize; wrapMode: Text.Wrap }
            Text { textFormat: Text.PlainText; width: parent.width; visible: sr.hint !== ""; text: sr.hint; color: Theme.textMuted; font.pixelSize: 11; wrapMode: Text.Wrap }
        }
        Item {
            id: holder
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            width: childrenRect.width
            height: childrenRect.height
        }
    }

    component Note: Text {
        textFormat: Text.PlainText
        readonly property string searchText: text
        readonly property bool sectionHit: parent && parent.parent ? parent.parent.titleHit === true : false
        visible: sectionHit || page.matches(searchText)
        Layout.fillWidth: true
        color: Theme.textMuted
        font.pixelSize: Theme.fontSize
        wrapMode: Text.Wrap
        lineHeight: 1.35
    }

    component Section: Item {
        id: sec
        property string sectionId
        property string title
        /// Extra words that match the whole section in a settings search.
        property string keywords
        readonly property bool titleHit: page.searching && page.matches(title + " " + keywords)
        readonly property bool anyHit: {
            if (!page.searching || titleHit) return true;
            const kids = bodyCol.children;
            for (let i = 0; i < kids.length; ++i)
                if (kids[i].searchText !== undefined && page.matches(kids[i].searchText)) return true;
            return false;
        }
        visible: anyHit
        default property alias body: bodyCol.data
        width: parent ? parent.width : 600
        implicitHeight: bodyCol.implicitHeight + 70
        height: implicitHeight
        Text {
            id: head
            textFormat: Text.PlainText
            text: sec.title
            color: "#e4e8f0"
            font.pixelSize: 18
            font.weight: Font.Medium
            y: 8
        }
        Rectangle { y: 44; width: parent.width; height: 1; color: Theme.separator; opacity: 0.6 }
        ColumnLayout {
            id: bodyCol
            y: 58
            width: parent.width
            spacing: 4
        }
    }

    // ---------- header ----------
    Item {
        id: header
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        height: 68
        MenuButton {
            id: menuButton
            anchors.left: parent.left
            anchors.leftMargin: 12
            anchors.verticalCenter: parent.verticalCenter
        }
        Text {
            anchors.left: menuButton.visible ? menuButton.right : parent.left
            anchors.leftMargin: menuButton.visible ? 8 : 32
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Settings")
            color: Theme.text
            font.pixelSize: 22
            font.weight: Font.DemiBold
        }
        PbTextField {
            id: searchField
            anchors.right: parent.right
            anchors.rightMargin: 32
            anchors.verticalCenter: parent.verticalCenter
            width: 260
            leadingIcon: "search"
            placeholderText: qsTr("Search settings")
            Accessible.name: qsTr("Search settings")
            onTextChanged: page.query = text
            Keys.onEscapePressed: event => {
                if (text !== "") { text = ""; event.accepted = true; }
                else event.accepted = false;
            }
        }
        Shortcut {
            sequences: [StandardKey.Find]
            onActivated: { searchField.forceActiveFocus(); searchField.selectAll(); }
        }
        Text {
            textFormat: Text.PlainText
            anchors.right: searchField.left
            anchors.rightMargin: 16
            anchors.verticalCenter: parent.verticalCenter
            text: page.prefError !== "" ? page.prefError : qsTr("Saved")
            color: page.prefError !== "" ? Theme.red : Theme.green
            opacity: page.prefError !== "" || page.savedFlash ? 1 : 0
            font.pixelSize: 12
            Behavior on opacity { NumberAnimation { duration: 200 } }
        }
    }

    // ---------- sticky nav ----------
    Item {
        id: nav
        anchors.top: header.bottom
        anchors.left: parent.left
        anchors.leftMargin: 24
        width: 180
        height: navColumn.height

        Rectangle {
            id: indicator
            width: parent.width
            height: 32
            radius: 8
            color: "#252a35"
            visible: page.anyShown
            y: (navColumn.children[Math.max(0, page.sections.findIndex(s => s.id === page.activeSection))] || { y: 0 }).y
            Behavior on y { NumberAnimation { duration: 220; easing.type: Easing.OutCubic } }
        }
        Column {
            id: navColumn
            width: parent.width
            Repeater {
                model: page.sections
                delegate: Item {
                    id: navItem
                    required property var modelData
                    width: navColumn.width
                    height: 32
                    visible: page.sectionShown(modelData.id)
                    activeFocusOnTab: true
                    Accessible.role: Accessible.Button
                    Accessible.onPressAction: page.jumpTo(navItem.modelData.id)
                    Accessible.name: modelData.label
                    Keys.onReturnPressed: page.jumpTo(modelData.id)
                    Keys.onSpacePressed: page.jumpTo(modelData.id)
                    Text {
                        textFormat: Text.PlainText
                        anchors.left: parent.left
                        anchors.leftMargin: 12
                        anchors.verticalCenter: parent.verticalCenter
                        text: navItem.modelData.label
                        color: page.activeSection === navItem.modelData.id ? "#f1f1f7" : "#a5a9b4"
                        font.pixelSize: Theme.fontSize
                    }
                    FocusRing { shown: navItem.activeFocus; baseRadius: 8 }
                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                    TapHandler { onTapped: page.jumpTo(navItem.modelData.id) }
                }
            }
        }
    }

    // ---------- content ----------
    Flickable {
        id: flick
        WheelScroller { flickable: flick }
        anchors.top: header.bottom
        anchors.bottom: parent.bottom
        anchors.left: nav.right
        anchors.leftMargin: 28
        anchors.right: parent.right
        anchors.rightMargin: 24
        contentWidth: width
        contentHeight: sectionColumn.height + 120
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        onContentYChanged: page.updateActive()
        ScrollBar.vertical: ScrollBar {}

        Column {
            id: sectionColumn
            width: Math.min(flick.width, 720)
            spacing: 14

            Text {
                textFormat: Text.PlainText
                visible: !page.anyShown
                width: parent.width
                topPadding: 24
                text: qsTr("No settings match “%1”.").arg(page.query.trim())
                color: Theme.textMuted
                font.pixelSize: Theme.fontSize
                wrapMode: Text.Wrap
            }

            Section {
                sectionId: "appearance"
                title: qsTr("Appearance")
                keywords: "theme dark backdrop"
                Note { text: qsTr("Near-black gallery. The viewer backdrop is a blurred, dimmed rendition of the current image.") }
            }

            Section {
                sectionId: "gallery"
                title: qsTr("Gallery")
                SettingRow {
                    label: qsTr("Thumbnail size")
                    hint: qsTr("Shared across galleries")
                    PbSlider {
                        from: 110; to: 300; stepSize: 1
                        value: Prefs.rowHeight
                        Accessible.name: qsTr("Thumbnail size")
                        onMoved: Prefs.rowHeight = value
                        onPressedChanged: if (!pressed) page.flashSaved()
                    }
                }
                SettingRow {
                    label: qsTr("Rounded corners")
                    hint: qsTr("Off shows thumbnails as plain rectangles")
                    PbSwitch {
                        checked: !Prefs.squareTiles
                        Accessible.name: qsTr("Rounded corners")
                        onToggled: { Prefs.squareTiles = !checked; page.flashSaved(); }
                    }
                }
            }

            Section {
                sectionId: "viewer"
                title: qsTr("Viewer")
                SettingRow {
                    label: qsTr("Enlarge from width")
                    hint: qsTr("Source pixels. Width or height can qualify the image")
                    NumberField { prefKey: "panbooru-viewer-min-width"; fallback: 1920; lo: 0; hi: 20000; onSaved: page.flashSaved() }
                }
                SettingRow {
                    label: qsTr("Enlarge from height")
                    hint: qsTr("Source pixels")
                    NumberField { prefKey: "panbooru-viewer-min-height"; fallback: 1080; lo: 0; hi: 20000; onSaved: page.flashSaved() }
                }
                SettingRow {
                    label: qsTr("Image preload count")
                    hint: qsTr("Neighboring full-size images. Videos preload the poster only")
                    NumberField { prefKey: "panbooru-preload-count"; fallback: 3; lo: 0; hi: 20; onSaved: page.flashSaved() }
                }
                SettingRow {
                    label: qsTr("Viewer image size")
                    hint: qsTr("Sample opens faster. Original is full size")
                    PbComboBox {
                        model: [qsTr("Sample"), qsTr("Original")]
                        implicitWidth: 140
                        Accessible.name: qsTr("Viewer image size")
                        currentIndex: Prefs.get("panbooru-viewer-size", "sample") === "original" ? 1 : 0
                        onActivated: index => { Prefs.set("panbooru-viewer-size", index === 1 ? "original" : "sample"); page.flashSaved(); }
                    }
                }
                SettingRow {
                    label: qsTr("Next after add")
                    hint: qsTr("In the viewer, a quick add to the target album advances to the next image")
                    PbSwitch {
                        checked: Prefs.nextAfterAdd
                        Accessible.name: qsTr("Next after add")
                        onToggled: { Prefs.nextAfterAdd = checked; page.flashSaved(); }
                    }
                }
            }

            Section {
                sectionId: "playback"
                title: qsTr("Playback")
                keywords: "video sound volume mute loop autoplay"
                Note { text: qsTr("Videos play on first open, with sound unless they were muted, and loop at the end. Volume and mute stay with the player.") }
            }

            Section {
                sectionId: "downloads"
                title: qsTr("Downloads")
                Note { text: qsTr("Saving one image downloads the original file. A selection of originals downloads as one ZIP.") }
                SettingRow {
                    label: qsTr("Download folder")
                    hint: Downloads.directoryLocked
                          ? qsTr("%1 (set by PANBOORU_DOWNLOAD_DIR)").arg(Downloads.directory)
                          : Downloads.directory
                    searchText: label + " path location directory save"
                    RowLayout {
                        spacing: 6
                        PbButton {
                            text: qsTr("Reset")
                            visible: Downloads.customDirectory && !Downloads.directoryLocked
                            onClicked: { Downloads.resetDirectory(); page.flashSaved(); }
                        }
                        PbButton {
                            text: qsTr("Change…")
                            enabled: !Downloads.directoryLocked
                            Accessible.name: qsTr("Change download folder")
                            onClicked: {
                                folderDialog.currentFolder = (Downloads.directory.startsWith("/") ? "file://" : "file:///") + Downloads.directory;
                                folderDialog.open();
                            }
                        }
                    }
                }
            }

            Section {
                sectionId: "blacklist"
                title: qsTr("Blacklist")
                keywords: "blacklist tags hide blur exclude filter block mute edit"
                Note {
                    Layout.bottomMargin: 8
                    text: qsTr("Gelbooru searches leave out posts with these tags. Space or a new line separates tags; # starts a comment line.")
                }
                // Global list: the switch for this workspace sits in its heading.
                ColumnLayout {
                    readonly property string searchText: qsTr("Edit global blacklist tags all workspaces use in %1, turn off to use only its own list").arg(Workspace.currentName)
                    readonly property bool sectionHit: parent && parent.parent ? parent.parent.titleHit === true : false
                    visible: sectionHit || page.matches(searchText)
                    Layout.fillWidth: true
                    spacing: 6
                    SettingRow {
                        visible: true
                        label: qsTr("Global")
                        hint: qsTr("All workspaces that use it.")
                        Row {
                            spacing: 10
                            Text {
                                textFormat: Text.PlainText
                                anchors.verticalCenter: parent.verticalCenter
                                text: qsTr("Use in %1").arg(Workspace.currentName)
                                color: Theme.textMuted
                                font.pixelSize: Theme.fontSize
                                font.family: Theme.fontFamily
                            }
                            PbSwitch {
                                checked: blacklist.useGlobal
                                enabled: blacklist.loaded
                                Accessible.name: qsTr("Use global blacklist in %1").arg(Workspace.currentName)
                                onToggled: { blacklist.setUseGlobal(checked); checked = Qt.binding(() => blacklist.useGlobal); }
                            }
                        }
                    }
                    BlacklistField {
                        Layout.fillWidth: true
                        controller: blacklist
                        list: "global"
                        label: qsTr("Global blacklist")
                        dimmed: !blacklist.useGlobal
                        enabled: blacklist.loaded
                        scrollTarget: flick
                    }
                }
                ColumnLayout {
                    readonly property string searchText: qsTr("Edit blacklist for %1").arg(Workspace.currentName) + " tags workspace own list"
                    readonly property bool sectionHit: parent && parent.parent ? parent.parent.titleHit === true : false
                    visible: sectionHit || page.matches(searchText)
                    Layout.fillWidth: true
                    Layout.topMargin: 10
                    Layout.bottomMargin: 10
                    spacing: 6
                    SettingRow {
                        visible: true
                        label: Workspace.currentName
                        hint: qsTr("Only in %1.").arg(Workspace.currentName)
                    }
                    BlacklistField {
                        Layout.fillWidth: true
                        controller: blacklist
                        list: "workspace"
                        label: qsTr("Blacklist for %1").arg(Workspace.currentName)
                        enabled: blacklist.loaded
                        scrollTarget: flick
                    }
                }
                SettingRow {
                    label: qsTr("In albums and favorites")
                    hint: qsTr("How your own saved posts with these tags are shown. Blurred posts open blurred; Show reveals one.")
                    searchText: label + " " + hint + " blur hide show"
                    PbComboBox {
                        readonly property var modes: ["blur", "hide", "show"]
                        model: [qsTr("Blur"), qsTr("Hide"), qsTr("Show")]
                        implicitWidth: 170
                        Accessible.name: qsTr("Blacklisted posts in albums and favorites")
                        currentIndex: Math.max(0, modes.indexOf(Prefs.blacklistCollectionsMode))
                        onActivated: index => { Prefs.blacklistCollectionsMode = modes[index]; page.flashSaved(); }
                    }
                }
            }

            Section {
                sectionId: "workspaces"
                title: qsTr("Workspaces")
                SettingRow {
                    label: qsTr("Create new workspaces in safe mode")
                    hint: qsTr("Safe workspaces show only General-rated posts and albums marked “Show in safe mode”. A workspace's mode is chosen when it is created and can't be changed.")
                    PbSwitch {
                        checked: Prefs.safeModeDefault
                        Accessible.name: qsTr("Create new workspaces in safe mode")
                        onToggled: { Prefs.safeModeDefault = checked; page.flashSaved(); }
                    }
                }
            }

            Section {
                sectionId: "backup"
                title: qsTr("Backup")
                keywords: "backup back up restore export copy library"
                Note { text: qsTr("A backup is a folder with your library and every stored original. Credentials are not included: enter them again after a restore.") }
                Text {
                    textFormat: Text.PlainText
                    visible: page.restoreNotice !== ""
                    Layout.fillWidth: true
                    text: page.restoreNotice
                    color: backups.lastRestore.ok ? Theme.green : Theme.red
                    font.pixelSize: Theme.fontSize
                    wrapMode: Text.Wrap
                    Accessible.role: Accessible.AlertMessage
                }
                SettingRow {
                    label: qsTr("Back up library")
                    hint: backups.lastBackup !== "" ? qsTr("Last backup: %1").arg(backups.lastBackup)
                                                    : qsTr("Creates a new folder inside the folder you choose. Library changes wait until it is done.")
                    searchText: label + " " + hint + " backup copy"
                    PbButton {
                        text: backups.phase === "backup" ? qsTr("Backing up…") : qsTr("Back up…")
                        enabled: !backups.busy
                        Accessible.name: qsTr("Back up library")
                        onClicked: {
                            page.backupError = "";
                            backupDialog.currentFolder = page.fileUrl(backups.defaultFolder);
                            backupDialog.open();
                        }
                    }
                }
                ColumnLayout {
                    visible: backups.phase === "backup"
                    Layout.fillWidth: true
                    spacing: 6
                    PbProgressBar {
                        Layout.fillWidth: true
                        indeterminate: backups.total === 0
                        value: backups.total > 0 ? backups.copied / backups.total : 0
                    }
                    Text {
                        textFormat: Text.PlainText
                        text: backups.total > 0 ? qsTr("Copying originals: %1 of %2").arg(backups.copied).arg(backups.total)
                                                : qsTr("Copying the library…")
                        color: Theme.textMuted
                        font.pixelSize: 12
                    }
                }
                SettingRow {
                    label: qsTr("Restore from a backup")
                    hint: qsTr("Replaces the current library with a backup. The current library is kept in a folder next to it, and Panbooru restarts.")
                    searchText: label + " " + hint + " restore"
                    PbButton {
                        text: backups.phase === "inspect" ? qsTr("Checking…") : backups.phase === "restore" ? qsTr("Restoring…") : qsTr("Restore…")
                        enabled: !backups.busy
                        Accessible.name: qsTr("Restore from a backup")
                        onClicked: {
                            page.backupError = "";
                            restoreDialog.currentFolder = page.fileUrl(backups.defaultFolder);
                            restoreDialog.open();
                        }
                    }
                }
                Text {
                    textFormat: Text.PlainText
                    visible: page.backupStatus !== "" || page.backupError !== ""
                    Layout.fillWidth: true
                    text: page.backupError !== "" ? page.backupError : page.backupStatus
                    color: page.backupError !== "" ? Theme.red : Theme.green
                    font.pixelSize: Theme.fontSize
                    wrapMode: Text.Wrap
                    Accessible.role: Accessible.AlertMessage
                }
            }

            Section {
                sectionId: "shortcuts"
                title: qsTr("Keyboard shortcuts")
                Note { text: qsTr("Switching views has no shortcut. Click a binding, then press the new combination. Escape cancels.") }
                Repeater {
                    model: Shortcuts.definitions()
                    delegate: ShortcutRow {
                        required property var modelData
                        Layout.fillWidth: true
                        shortcutId: modelData.id
                        label: modelData.label
                        detail: modelData.detail
                        userscript: modelData.userscript
                    }
                }
            }

            Section {
                sectionId: "gelbooru"
                title: qsTr("Gelbooru connection")
                keywords: "credentials account login validate import favorites"
                Text {
                    textFormat: Text.PlainText
                    visible: page.credStatus !== ""
                    text: page.credStatus
                    color: page.credStatusError ? Theme.red : Theme.green
                    font.pixelSize: Theme.fontSize
                    Accessible.role: Accessible.AlertMessage
                }
                SettingRow {
                    label: qsTr("User ID")
                    hint: qsTr("Stored credentials are never shown")
                    PbTextField {
                        id: userIdField
                        width: 240
                        enabled: !page.credBusy
                        placeholderText: page.credConfigured ? qsTr("Enter to replace") : qsTr("User ID")
                        inputMethodHints: Qt.ImhDigitsOnly | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
                        Accessible.name: qsTr("Gelbooru user ID")
                        // Gelbooru shows "&api_key=…&user_id=…": a paste of it fills both fields.
                        onTextChanged: page.takeCredentialString(text)
                    }
                }
                SettingRow {
                    label: qsTr("API key")
                    hint: qsTr("Validated before it is saved. The stored key cannot be viewed")
                    RowLayout {
                        spacing: 6
                        PbTextField {
                            id: apiKeyField
                            Layout.preferredWidth: 240
                            enabled: !page.credBusy
                            echoMode: showKey.checked ? TextInput.Normal : TextInput.Password
                            placeholderText: page.credConfigured ? qsTr("Enter to replace") : qsTr("API key")
                            inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                            Accessible.name: qsTr("Gelbooru API key")
                            onTextChanged: {
                                if (text === "") showKey.checked = false;
                                page.takeCredentialString(text);
                            }
                        }
                        IconButton {
                            id: showKey
                            visible: apiKeyField.text.length > 0
                            checkable: true
                            iconName: "search"
                            label: checked ? qsTr("Hide key") : qsTr("Show key")
                        }
                    }
                }
                RowLayout {
                    Layout.topMargin: 6
                    PbButton {
                        text: page.validating ? qsTr("Validating…") : page.saving ? qsTr("Saving…") : qsTr("Validate")
                        variant: "primary"
                        enabled: !page.credBusy && /^\d+$/.test(userIdField.text.trim()) && apiKeyField.text.length > 0
                        onClicked: page.validate(userIdField, apiKeyField)
                    }
                }

                Text {
                    Layout.topMargin: 18
                    text: qsTr("Import favorites")
                    color: Theme.text
                    font.weight: Font.Medium
                }
                Note { text: qsTr("Adds every favorite of a Gelbooru account to Favorites. It runs as a background task.") }
                RowLayout {
                    spacing: 8
                    PbTextField {
                        id: favAccount
                        Layout.preferredWidth: 200
                        placeholderText: qsTr("User ID")
                        inputMethodHints: Qt.ImhDigitsOnly | Qt.ImhSensitiveData
                        enabled: page.credConfigured && !page.favoriteRunning
                        Accessible.name: qsTr("Gelbooru account to import favorites from")
                    }
                    PbButton {
                        text: page.importing ? qsTr("Starting…") : page.favoriteRunning ? qsTr("Importing…") : qsTr("Import")
                        enabled: page.credConfigured && /^\d+$/.test(favAccount.text.trim()) && !page.importing && !page.favoriteRunning
                        onClicked: page.importFavorites(favAccount.text.trim())
                    }
                }
                Text {
                    visible: !page.credConfigured
                    text: qsTr("Validate Gelbooru credentials above to import favorites.")
                    color: Theme.textMuted
                    font.pixelSize: 12
                }
                Text {
                    textFormat: Text.PlainText
                    visible: page.importError !== ""
                    text: page.importError
                    color: Theme.red
                    font.pixelSize: 12
                    Accessible.role: Accessible.AlertMessage
                }
                Repeater {
                    model: page.favoriteTasks
                    delegate: TaskCard {
                        required property var modelData
                        Layout.fillWidth: true
                        title: modelData.state === "failed" ? qsTr("Import failed") : modelData.state === "paused" ? qsTr("Import paused")
                               : modelData.state === "queued" ? qsTr("Import queued") : qsTr("Importing favorites")
                        stateText: modelData.stateText
                        tone: modelData.tone
                        percent: modelData.state === "queued" ? -2 : modelData.percent
                        detail: modelData.state === "failed" ? "" : modelData.state === "queued" ? qsTr("Waiting to start") : modelData.detail
                        detailEnd: modelData.state === "failed" ? "" : (modelData.detailEnd || "")
                        error: modelData.state === "failed" ? modelData.failure : ""
                        errorTail: modelData.state === "failed" ? qsTr("%1 before it stopped.").arg(modelData.failedCount) : ""
                        actions: modelData.state === "failed" ? [{ id: "retry", label: qsTr("Retry") }]
                            : modelData.state === "paused" ? [{ id: "resume", label: qsTr("Resume") }]
                            : modelData.state === "queued" ? [] : [{ id: "pause", label: qsTr("Pause") }]
                        closeAction: modelData.state === "failed" ? { id: "dismiss", label: qsTr("Dismiss") }
                                                                  : { id: "cancel", label: qsTr("Cancel") }
                        onAction: id => Library.importAction(modelData.id, id)
                    }
                }
            }
        }
    }

    FolderDialog {
        id: folderDialog
        title: qsTr("Choose download folder")
        onAccepted: {
            if (Downloads.chooseDirectory(selectedFolder))
                page.flashSaved();
            else
                page.prefError = qsTr("That folder can't be written to.");
        }
    }

    FolderDialog {
        id: backupDialog
        title: qsTr("Choose where to put the backup")
        onAccepted: {
            page.backupStatus = "";
            backups.backup(selectedFolder);
        }
    }

    FolderDialog {
        id: restoreDialog
        title: qsTr("Choose a Panbooru backup folder")
        onAccepted: {
            page.backupStatus = "";
            page.restoreFolder = selectedFolder;
            backups.inspect(selectedFolder);
        }
    }

    ConfirmDialog {
        id: confirmRestore
        property var info: ({})
        title: qsTr("Restore this backup?")
        message: qsTr("The backup from %1 has %2 originals (%3). It replaces the current library, which is moved to a “Replaced-library” folder in the data folder. Panbooru restarts to restore it.")
                 .arg(info.createdAt ? new Date(info.createdAt).toLocaleString(Qt.locale(), Locale.ShortFormat) : qsTr("an unknown date"))
                 .arg(info.originals >= 0 ? info.originals : "?")
                 .arg(page.formatBytes(info.bytes || 0))
        confirmText: qsTr("Restore and restart")
        danger: true
        onAccepted: backups.restore(page.restoreFolder)
    }

    BackupController {
        id: backups
        onBackedUp: (folder, originals, bytes) => {
            page.backupStatus = qsTr("Backed up %1 originals (%2) to %3").arg(originals).arg(page.formatBytes(bytes)).arg(folder);
        }
        onInspected: info => {
            confirmRestore.info = info;
            confirmRestore.open();
        }
        onRestoreScheduled: restartNow()
        onFailed: message => page.backupError = message || qsTr("That did not work.")
    }

    property string backupStatus: ""
    property string backupError: ""
    property var restoreFolder
    // A function, not a binding block: qmlcachegen (Qt 6.12) crashes compiling this as a binding.
    readonly property string restoreNotice: restoreNoticeFor(backups.lastRestore)
    function restoreNoticeFor(r) {
        if (!r || r.ok === undefined) return "";
        if (!r.ok) return qsTr("The restore did not finish: %1 The library was left as it was.").arg(r.error);
        return r.replaced ? qsTr("Restored %1 originals from %2. The previous library is in %3.").arg(r.originals).arg(r.folder).arg(r.replaced)
                          : qsTr("Restored %1 originals from %2.").arg(r.originals).arg(r.folder);
    }
    function fileUrl(path) {
        return (path.startsWith("/") ? "file://" : "file:///") + path;
    }
    function formatBytes(n) {
        const units = ["B", "KB", "MB", "GB", "TB"];
        let i = 0;
        while (n >= 1024 && i < units.length - 1) { n /= 1024; ++i; }
        return (i === 0 ? n : n.toFixed(1)) + " " + units[i];
    }

    // ---------- state and actions ----------
    property string credStatus: ""
    property bool credStatusError: false
    property string importError: ""
    readonly property bool credConfigured: settings.configured
    // Validating includes storing the accepted credentials: both last until the keychain write finished.
    readonly property bool validating: settings.validating
    readonly property bool saving: settings.saving
    readonly property bool credBusy: validating || saving
    readonly property bool importing: settings.importing
    readonly property var favoriteTasks: (Library.tasks.imports || []).filter(t => t.source === "gelbooru-favorites")
    readonly property bool favoriteRunning: favoriteTasks.some(t => t.state === "queued" || t.state === "leased" || t.state === "paused")

    // Credentials only go to the backend; the stored ones never come back here.
    SettingsController {
        id: settings
        onStateChanged: {
            if (unavailable) {
                page.credStatus = qsTr("The keychain could not be read, so Gelbooru requests are not authenticated. Allow access and reopen Settings.");
                page.credStatusError = true;
            } else if (configured && page.credStatus === "") {
                page.credStatus = qsTr("Credentials saved");
                page.credStatusError = false;
            }
        }
        onCredentialsValidated: {
            userIdField.text = "";
            apiKeyField.text = "";
            page.credStatus = qsTr("Credentials saved");
            page.credStatusError = false;
        }
        onValidationFailed: message => {
            const base = message || qsTr("Validation failed");
            page.credStatus = page.credConfigured ? qsTr("%1. The saved credentials were kept.").arg(base.replace(/\.$/, "")) : base;
            page.credStatusError = true;
        }
        onSaveFailed: message => {
            page.credStatus = message || qsTr("Credentials could not be stored");
            page.credStatusError = true;
        }
        onClearFailed: message => {
            page.credStatus = message || qsTr("Credentials could not be removed");
            page.credStatusError = true;
        }
        onImportStarted: Library.refreshJobs()
        onImportFailed: message => page.importError = message || qsTr("The import could not be started.")
    }

    // Tag blacklist (docs/features/tag-blacklist.md): the held workspace's lists and switch.
    BlacklistController {
        id: blacklist
        onSaved: page.flashSaved()
        onSaveFailed: message => page.prefError = message || qsTr("Could not save the blacklist.")
    }

    onParamsChanged: if (params && params.section) Qt.callLater(function () { page.jumpTo(page.params.section); })

    Component.onCompleted: {
        settings.refresh();
        Library.refreshJobs();
    }

    // Only `validate` replaces the stored credentials, and only after Gelbooru accepted them.
    // Typing, focus changes and Escape just edit these fields; the saved pair stays in use.
    function validate(userField, keyField) {
        if (credBusy) return;
        credStatus = "";
        settings.validate(userField.text.trim(), keyField.text.trim());
    }

    // A pasted "&api_key=…&user_id=…" (either order, either field) fills both fields and starts
    // validation; nothing is stored unless that succeeds.
    function takeCredentialString(text) {
        if (!settings.looksLikeCredentials(text)) return;
        const r = settings.parseCredentials(text);
        if (!r.ok) {
            credStatus = qsTr("Paste the whole “&api_key=…&user_id=…” line from Gelbooru's account options.");
            credStatusError = true;
            return;
        }
        userIdField.text = r.userId;
        apiKeyField.text = r.apiKey;
        credStatus = "";
        Qt.callLater(function () {
            if (/^\d+$/.test(userIdField.text.trim()) && apiKeyField.text.length > 0)
                page.validate(userIdField, apiKeyField);
        });
    }

    function importFavorites(accountId) {
        // Only ever called from the Import button.
        importError = "";
        settings.importFavorites(accountId);
    }

    // ---------- inline controls ----------
    component NumberField: PbTextField {
        id: nf
        property string prefKey
        property int fallback: 0
        property int lo: 0
        property int hi: 100
        signal saved()
        implicitWidth: 110
        horizontalAlignment: TextInput.AlignRight
        inputMethodHints: Qt.ImhDigitsOnly
        validator: IntValidator { bottom: nf.lo; top: nf.hi }
        text: String(Prefs.get(prefKey, fallback))
        Accessible.name: prefKey
        onEditingFinished: {
            const v = Math.max(lo, Math.min(hi, Math.round(Number(text))));
            const n = isNaN(v) ? fallback : v;
            text = String(n);
            Prefs.set(prefKey, String(n));
            saved();
        }
    }

    component ShortcutRow: Item {
        id: sc
        property string shortcutId
        property string label
        property string detail
        property bool userscript: false   // works only with a browser userscript (Copy userscript)
        property bool copied: false
        readonly property string searchText: label + " " + detail + " shortcut" + (userscript ? " userscript" : "")
        readonly property bool sectionHit: parent && parent.parent ? parent.parent.titleHit === true : false
        visible: sectionHit || page.matches(searchText)
        property bool capturing: false
        property string conflictId: ""
        readonly property int rev: Shortcuts.revision
        readonly property var chordList: { rev; return Shortcuts.chords(shortcutId); }

        implicitHeight: Math.max(48, info.implicitHeight + 14)
        Accessible.name: label

        Column {
            id: info
            anchors.left: parent.left
            anchors.right: controls.left
            anchors.rightMargin: 12
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2
            Text { textFormat: Text.PlainText; width: parent.width; text: sc.label; color: Theme.text; font.pixelSize: Theme.fontSize }
            Text { textFormat: Text.PlainText; width: parent.width; text: sc.detail; color: Theme.textMuted; font.pixelSize: 11; wrapMode: Text.Wrap }
            Text {
                visible: sc.userscript
                width: parent.width
                text: qsTr("Needs the Panbooru userscript in your browser. Copy it, then paste it into a new script in Tampermonkey or Violentmonkey. Without it, this opens the post page like Open booru page.")
                color: Theme.textMuted
                font.pixelSize: 11
                wrapMode: Text.Wrap
            }
            Text {
                textFormat: Text.PlainText
                visible: sc.conflictId !== ""
                width: parent.width
                color: Theme.red
                font.pixelSize: 11
                text: qsTr("Already used by “%1”. Change or clear that binding first.")
                      .arg((Shortcuts.definitions().find(d => d.id === sc.conflictId) || { label: sc.conflictId }).label)
                Accessible.role: Accessible.AlertMessage
            }
        }

        Row {
            id: controls
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            spacing: 6

            FocusScope {
                id: capture
                width: Math.max(110, chordText.implicitWidth + 28)
                height: 30
                activeFocusOnTab: true
                Accessible.role: Accessible.Button
                Accessible.onPressAction: { capture.forceActiveFocus(); sc.startCapture(); }
                Accessible.name: sc.capturing ? qsTr("Press a key combination") : qsTr("%1 shortcut: %2").arg(sc.label).arg(chordText.text)
                Keys.onPressed: event => {
                    if (!sc.capturing) {
                        if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Space) {
                            sc.startCapture();
                            event.accepted = true;
                        }
                        return;
                    }
                    event.accepted = true;
                    if (event.key === Qt.Key_Escape) { sc.stopCapture(); return; }
                    const chord = Shortcuts.capture(event);
                    if (!chord.key) return;      // a bare modifier: keep waiting
                    const r = Shortcuts.set(sc.shortcutId, chord);
                    if (!r.ok) { sc.conflictId = r.conflict; return; }
                    sc.stopCapture();
                    page.flashSaved();
                }
                // Win over Shortcut items and other accelerators while recording.
                Keys.onShortcutOverride: event => { if (sc.capturing) event.accepted = true; }
                onActiveFocusChanged: if (!activeFocus && sc.capturing) sc.stopCapture()
                Rectangle {
                    anchors.fill: parent
                    radius: 7
                    color: sc.capturing ? Theme.popupActive : capHover.hovered ? Theme.buttonHover : Theme.buttonBg
                    border.width: 1
                    border.color: sc.conflictId !== "" ? Theme.red : sc.capturing ? Theme.focus : "#3a4252"
                    FocusRing { shown: capture.activeFocus && !sc.capturing; baseRadius: 7 }
                }
                Text {
                    id: chordText
                    textFormat: Text.PlainText
                    anchors.centerIn: parent
                    text: sc.capturing ? qsTr("Press keys…") : (sc.chordList.length ? sc.chordList.map(c => c.text).join("  /  ") : qsTr("Unassigned"))
                    color: sc.chordList.length || sc.capturing ? Theme.text : Theme.textFaint
                    font.pixelSize: 12
                }
                HoverHandler { id: capHover; cursorShape: Qt.PointingHandCursor }
                TapHandler { onTapped: sc.capturing ? sc.stopCapture() : sc.startCapture() }
            }
            TaskButton {
                visible: sc.userscript
                text: sc.copied ? qsTr("Copied") : qsTr("Copy userscript")
                quiet: true
                height: 30
                onClicked: {
                    sc.copied = Shortcuts.copyUserscript(sc.shortcutId);
                    if (sc.copied) copiedReset.restart();
                }
                Timer { id: copiedReset; interval: 2000; onTriggered: sc.copied = false }
            }
            TaskButton {
                text: qsTr("Clear")
                quiet: true
                visible: sc.chordList.length > 0
                height: 30
                onClicked: { sc.conflictId = ""; Shortcuts.clear(sc.shortcutId); page.flashSaved(); }
            }
            TaskButton {
                text: qsTr("Reset")
                quiet: true
                visible: Shortcuts.isCustom(sc.shortcutId) && sc.rev >= 0
                height: 30
                onClicked: {
                    sc.conflictId = "";
                    // Resetting must not create a duplicate binding.
                    Shortcuts.reset(sc.shortcutId);
                    page.flashSaved();
                }
            }
        }

        // Shortcuts.capturing keeps global keys and the native menu accelerators (Cmd+T, Cmd+W,
        // ...) from acting on the combination before it reaches the capture field.
        function startCapture() {
            conflictId = "";
            capturing = true;
            Shortcuts.capturing = true;
            capture.forceActiveFocus();
            Layers.push(sc, stopCapture);
        }
        function stopCapture() {
            if (capturing) Shortcuts.capturing = false;
            capturing = false;
            Layers.remove(sc);
        }
        Component.onDestruction: if (capturing) Shortcuts.capturing = false
    }
}
