import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Panbooru

// Settings (UI Decisions section 14): one scrolling page with a compact sticky section nav.
// Preferences save automatically; credentials save only after a successful Validate.
// Phone layout: a list of the sections, each opening as a screen of its own (`openSection`).
Item {
    id: page
    property var params: ({})

    readonly property var sections: [
        { id: "appearance", label: qsTr("Appearance") },
        { id: "gallery", label: qsTr("Gallery") },
        { id: "viewer", label: qsTr("Viewer") },
        { id: "playback", label: qsTr("Playback") },
        { id: "slideshow", label: qsTr("Slideshow") },
        { id: "downloads", label: qsTr("Downloads") },
        { id: "blacklist", label: qsTr("Blacklist") },
        { id: "workspaces", label: qsTr("Workspaces") },
        { id: "backup", label: qsTr("Backup") },
        { id: "shortcuts", label: qsTr("Keyboard shortcuts") },
        { id: "developer", label: qsTr("Developer") },
        { id: "boorus", label: qsTr("Boorus") },
        { id: "image-lookup", label: qsTr("Image lookup") }
    ]
    property string activeSection: "appearance"

    /// Phone layout: the section shown as a screen, "" for the list.
    property string openSection: ""
    readonly property bool listShown: Shell.compact && openSection === "" && !searching
    /// Something Back leaves: an open section or a search.
    readonly property bool phoneDeep: Shell.compact && !listShown
    /// The list's order: shortcuts matter least without a keyboard.
    readonly property var phoneSections: sections.filter(s => s.id !== "shortcuts")
                                                 .concat(sections.filter(s => s.id === "shortcuts"))
    function goBack() {
        if (searching)
            searchField.text = "";
        else
            openSection = "";
    }
    onOpenSectionChanged: flick.contentY = 0
    onPhoneDeepChanged: {
        if (phoneDeep) Layers.push(page, () => page.goBack());
        else Layers.remove(page);
    }
    Component.onDestruction: Layers.remove(page)
    Connections {
        target: Shell
        // Wide again: the page goes on at the section that was open.
        function onCompactChanged() {
            const id = page.openSection;
            if (Shell.compact || id === "")
                return;
            page.openSection = "";
            Qt.callLater(page.jumpTo, id);
        }
    }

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
        if (Shell.compact) {
            searchField.text = "";
            openSection = id;
            return;
        }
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
        implicitHeight: Shell.compact ? textCol.implicitHeight + (holder.height > 0 ? 8 + holder.height : 0) + 16
                                      : Math.max(44, textCol.implicitHeight + 16)
        Column {
            id: textCol
            width: Shell.compact ? parent.width : holder.x - 16
            y: Shell.compact ? 8 : Theme.centred(parent.height, height)
            spacing: 2
            Text { textFormat: Text.PlainText; width: parent.width; text: sr.label; color: Theme.text; font.pixelSize: Theme.fontSize; wrapMode: Text.Wrap }
            Text { textFormat: Text.PlainText; width: parent.width; visible: sr.hint !== ""; text: sr.hint; color: Theme.textMuted; font.pixelSize: 11; wrapMode: Text.Wrap }
        }
        Item {
            id: holder
            // In the phone layout under the label and as wide as the row, for fields to fill.
            x: Shell.compact ? 0 : parent.width - width
            y: Shell.compact ? textCol.y + textCol.height + 8 : Theme.centred(parent.height, height)
            width: Shell.compact ? parent.width : childrenRect.width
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
        visible: anyHit && (!Shell.compact || page.searching || page.openSection === sectionId)
        // An open section's name is the page title.
        readonly property bool headed: !Shell.compact || page.searching
        default property alias body: bodyCol.data
        width: parent ? parent.width : 600
        implicitHeight: bodyCol.implicitHeight + (headed ? 70 : 12)
        height: implicitHeight
        Text {
            id: head
            visible: sec.headed
            textFormat: Text.PlainText
            text: sec.title
            color: "#e4e8f0"
            font.pixelSize: 18
            font.weight: Font.Medium
            y: 8
        }
        Rectangle { visible: sec.headed; y: 44; width: parent.width; height: 1; color: Theme.separator; opacity: 0.6 }
        ColumnLayout {
            id: bodyCol
            y: sec.headed ? 58 : 0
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
        // Phone layout: the search field is a second row, on the list and during a search.
        readonly property bool searchRow: Shell.compact && page.openSection === ""
        readonly property real leadX: Shell.navInset > 0 ? Shell.pageMargin + Shell.navInset : 12
        height: 64 + (searchRow ? searchField.height + 8 : 0)
        MenuButton {
            id: menuButton
            x: header.leadX
            y: Theme.centred(64, height)
            visible: Shell.compact && !Shell.navPill && !page.phoneDeep
        }
        IconButton {
            id: backButton
            objectName: "settingsBack"
            x: header.leadX
            y: Theme.centred(64, height)
            visible: page.phoneDeep
            iconName: "left"
            label: qsTr("All settings")
            onClicked: page.goBack()
        }
        Text {
            id: pageTitle
            objectName: "pageTitle"
            textFormat: Text.PlainText
            x: menuButton.visible || backButton.visible ? menuButton.x + menuButton.width + 8
                                                        : Shell.navPill ? Shell.pageMargin + Shell.titleInset : Shell.compact ? 12 : 32
            y: Theme.centred(64, height)
            // The saved mark at the right has its room.
            width: Shell.compact ? Math.min(implicitWidth, parent.width - x - 60) : implicitWidth
            elide: Text.ElideRight
            text: Shell.compact && page.openSection !== ""
                  ? (page.sections.find(s => s.id === page.openSection) || { label: "" }).label : qsTr("Settings")
            color: Theme.text
            font.pixelSize: 22
            font.weight: Font.DemiBold
        }
        PbTextField {
            id: searchField
            visible: !Shell.compact || header.searchRow
            x: Shell.compact ? 12 : parent.width - 32 - width
            y: Shell.compact ? 64 : Theme.centred(64, height)
            width: Shell.compact ? parent.width - 24 : 260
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
            x: (Shell.compact ? parent.width - 12 : searchField.x - 16) - width
            y: Theme.centred(64, height)
            width: Shell.compact ? Math.min(implicitWidth, parent.width - 24 - pageTitle.x - pageTitle.width - 8)
                                 : implicitWidth
            wrapMode: Shell.compact ? Text.Wrap : Text.NoWrap
            maximumLineCount: 3
            elide: Shell.compact ? Text.ElideRight : Text.ElideNone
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
        visible: !Shell.compact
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

    // ---------- phone layout: the list of sections ----------
    Flickable {
        id: sectionList
        objectName: "settingsList"
        visible: page.listShown
        anchors.top: header.bottom
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        contentWidth: width
        contentHeight: listColumn.height + 24
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}
        Column {
            id: listColumn
            x: 12
            y: 8
            width: parent.width - 24
            Repeater {
                model: Shell.compact ? page.phoneSections : []
                delegate: Rectangle {
                    id: listRow
                    required property var modelData
                    objectName: "settingsRow"
                    width: listColumn.width
                    height: Theme.touchTarget
                    radius: 8
                    color: listTap.pressed ? "#252a35" : listHover.hovered ? "#1b1e25" : "transparent"
                    activeFocusOnTab: true
                    Accessible.role: Accessible.Button
                    Accessible.name: modelData.label
                    Accessible.onPressAction: page.jumpTo(listRow.modelData.id)
                    Keys.onReturnPressed: page.jumpTo(modelData.id)
                    Keys.onSpacePressed: page.jumpTo(modelData.id)
                    Text {
                        textFormat: Text.PlainText
                        anchors.left: parent.left
                        anchors.leftMargin: 8
                        anchors.right: chevron.left
                        anchors.rightMargin: 8
                        anchors.verticalCenter: parent.verticalCenter
                        text: listRow.modelData.label
                        elide: Text.ElideRight
                        color: Theme.text
                        font.pixelSize: Theme.fontSize + 1
                    }
                    Icon {
                        id: chevron
                        anchors.right: parent.right
                        anchors.rightMargin: 8
                        anchors.verticalCenter: parent.verticalCenter
                        name: "chevron-right"
                        size: 14
                        color: Theme.textMuted
                    }
                    FocusRing { shown: listRow.activeFocus; baseRadius: 8 }
                    HoverHandler { id: listHover; cursorShape: Qt.PointingHandCursor }
                    TapHandler { id: listTap; onTapped: page.jumpTo(listRow.modelData.id) }
                }
            }
        }
    }

    // ---------- content ----------
    Flickable {
        id: flick
        visible: !page.listShown
        WheelScroller { flickable: flick }
        anchors.top: header.bottom
        anchors.bottom: parent.bottom
        anchors.left: Shell.compact ? parent.left : nav.right
        anchors.leftMargin: Shell.compact ? 12 : 28
        anchors.right: parent.right
        anchors.rightMargin: Shell.compact ? 12 : 24
        contentWidth: width
        contentHeight: sectionColumn.height + (Shell.compact ? 24 : 120)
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
                visible: page.searching && !page.anyShown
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
                sectionId: "slideshow"
                title: qsTr("Slideshow")
                keywords: "slideshow autoplay advance automatic"
                SettingRow {
                    label: qsTr("Interval")
                    hint: qsTr("Seconds each post stays, 1 to 600")
                    NumberField { prefKey: "slideshow/interval"; fallback: 5; lo: 1; hi: 600; Accessible.name: qsTr("Interval"); onSaved: page.flashSaved() }
                }
                SettingRow {
                    label: qsTr("Play videos to end")
                    hint: qsTr("Off plays them muted for one interval")
                    PbSwitch {
                        objectName: "slideshowVideosToEnd"
                        checked: Prefs.slideshowVideosToEnd
                        Accessible.name: qsTr("Play videos to end")
                        onToggled: { Prefs.slideshowVideosToEnd = checked; page.flashSaved(); }
                    }
                }
                SettingRow {
                    label: qsTr("Longest video")
                    hint: qsTr("Longer videos go on to the next post after this time")
                    PbComboBox {
                        objectName: "slideshowLongestVideo"
                        readonly property var seconds: [30, 60, 120, 300, 600]
                        model: [qsTr("30 s"), qsTr("1 min"), qsTr("2 min"), qsTr("5 min"), qsTr("10 min")]
                        implicitWidth: 140
                        Accessible.name: qsTr("Longest video")
                        currentIndex: seconds.indexOf(Prefs.slideshowLongestVideo)
                        onActivated: index => { Prefs.slideshowLongestVideo = seconds[index]; page.flashSaved(); }
                    }
                }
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
                                // Beside the switch, however long the name is.
                                width: Shell.compact ? Math.min(implicitWidth, parent.parent.width - useGlobal.width - 10)
                                                     : implicitWidth
                                wrapMode: Shell.compact ? Text.Wrap : Text.NoWrap
                                text: qsTr("Use in %1").arg(Workspace.currentName)
                                color: Theme.textMuted
                                font.pixelSize: Theme.fontSize
                                font.family: Theme.fontFamily
                            }
                            PbSwitch {
                                id: useGlobal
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
                sectionId: "developer"
                title: qsTr("Developer")
                SettingRow {
                    label: qsTr("Developer mode")
                    hint: qsTr("Adds Copy MD5 to the viewer and the thumbnail menu")
                    PbSwitch {
                        checked: Prefs.developerMode
                        Accessible.name: qsTr("Developer mode")
                        onToggled: { Prefs.developerMode = checked; page.flashSaved(); }
                    }
                }
            }

            Section {
                sectionId: "boorus"
                title: qsTr("Boorus")
                keywords: "gelbooru credentials api key account login validate import favorites booru add default"
                BoorusSection {
                    readonly property bool sectionHit: parent && parent.parent ? parent.parent.titleHit === true : false
                    visible: sectionHit || page.matches(searchText)
                }
            }

            Section {
                sectionId: "image-lookup"
                title: qsTr("Image lookup")
                keywords: "saucenao find on gelbooru reverse image search source api key"
                ImageLookupSection {
                    readonly property bool sectionHit: parent && parent.parent ? parent.parent.titleHit === true : false
                    visible: sectionHit || page.matches(searchText)
                    onSaved: page.flashSaved()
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
        if (!r.ok && r.replaced) return qsTr("The restore did not finish: %1 Part of the previous library is still in %2.").arg(r.error).arg(r.replaced);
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
    // Tag blacklist (docs/features/tag-blacklist.md): the held workspace's lists and switch.
    BlacklistController {
        id: blacklist
        onSaved: page.flashSaved()
        onSaveFailed: message => page.prefError = message || qsTr("Could not save the blacklist.")
    }

    onParamsChanged: if (params && params.section) Qt.callLater(function () { page.jumpTo(page.params.section); })

    Component.onCompleted: Library.refreshJobs()

    // ---------- inline controls ----------
    component NumberField: PbTextField {
        id: nf
        property string prefKey
        property int fallback: 0
        property int lo: 0
        property int hi: 100
        signal saved()
        implicitWidth: 110
        width: Shell.compact && parent ? parent.width : implicitWidth
        horizontalAlignment: Shell.compact ? TextInput.AlignLeft : TextInput.AlignRight
        inputMethodHints: Qt.ImhDigitsOnly
        validator: IntValidator { bottom: nf.lo; top: nf.hi }
        text: String(Prefs.get(prefKey, fallback))
        Accessible.name: prefKey
        /// Typed into since the last save. Leaving the section or the page saves that too: an item
        /// that is hidden or destroyed does not finish editing.
        property bool typed: false
        onTextEdited: typed = true
        onEditingFinished: save()
        onVisibleChanged: if (!visible) saveTyped()
        Component.onDestruction: saveTyped()
        function saveTyped() {
            if (typed && acceptableInput)
                save();
        }
        function save() {
            typed = false;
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
        readonly property var chordList: rev >= 0 ? Shortcuts.chords(shortcutId) : []

        implicitHeight: Shell.compact ? info.implicitHeight + 8 + controls.height + 16
                                      : Math.max(48, info.implicitHeight + 14)
        Accessible.name: label

        Column {
            id: info
            width: Shell.compact ? parent.width : controls.x - 12
            y: Shell.compact ? 8 : Theme.centred(parent.height, height)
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

        Grid {
            id: controls
            // One row beside the label; under it in the phone layout, where four do not fit.
            columns: Shell.compact && sc.userscript ? 2 : 4
            x: Shell.compact ? 0 : parent.width - width
            y: Shell.compact ? info.y + info.height + 8 : Theme.centred(parent.height, height)
            spacing: 6

            FocusScope {
                id: capture
                width: Math.max(110, chordText.implicitWidth + 28)
                height: Math.max(30, Theme.touchTarget)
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
                    anchors.topMargin: Shell.compact ? (parent.height - Theme.touchFill) / 2 : 0
                    anchors.bottomMargin: anchors.topMargin
                    radius: Shell.compact ? height / 2 : 7
                    color: sc.capturing ? Theme.popupActive : capHover.hovered ? Theme.buttonHover : Theme.buttonBg
                    border.width: 1
                    border.color: sc.conflictId !== "" ? Theme.red : sc.capturing ? Theme.focus : "#3a4252"
                    FocusRing { shown: capture.activeFocus && !sc.capturing; baseRadius: parent.radius }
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
                height: Math.max(30, Theme.touchTarget)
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
                height: Math.max(30, Theme.touchTarget)
                onClicked: { sc.conflictId = ""; Shortcuts.clear(sc.shortcutId); page.flashSaved(); }
            }
            TaskButton {
                text: qsTr("Reset")
                quiet: true
                visible: sc.rev >= 0 && Shortcuts.isCustom(sc.shortcutId) // rev first: && stops at false
                height: Math.max(30, Theme.touchTarget)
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
