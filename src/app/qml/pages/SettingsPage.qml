import QtQuick
import QtQuick.Controls.Basic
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
        { id: "shortcuts", label: qsTr("Keyboard shortcuts") },
        { id: "account", label: qsTr("Account") },
        { id: "gelbooru", label: qsTr("Gelbooru connection") }
    ]
    property string activeSection: "appearance"
    property string jumpTarget: ""
    property bool savedFlash: false
    property string prefError: ""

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
        let current = sections[0].id;
        for (const s of sections) {
            const item = sectionItem(s.id);
            if (item && item.y <= y) current = s.id;
        }
        if (flick.contentY + flick.height >= flick.contentHeight - 4)
            current = sections[sections.length - 1].id;
        activeSection = current;
    }

    function jumpTo(id) {
        const item = sectionItem(id);
        if (!item) return;
        jumpTarget = id;
        activeSection = id;
        scrollAnim.to = Math.max(0, Math.min(item.y - 4, flick.contentHeight - flick.height));
        scrollAnim.restart();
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
        default property alias control: holder.data
        Layout.fillWidth: true
        implicitHeight: Math.max(44, textCol.implicitHeight + 16)
        Column {
            id: textCol
            anchors.left: parent.left
            anchors.right: holder.left
            anchors.rightMargin: 16
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2
            Text { width: parent.width; text: sr.label; color: Theme.text; font.pixelSize: Theme.fontSize; wrapMode: Text.Wrap }
            Text { width: parent.width; visible: sr.hint !== ""; text: sr.hint; color: Theme.textMuted; font.pixelSize: 11; wrapMode: Text.Wrap }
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
        default property alias body: bodyCol.data
        width: parent ? parent.width : 600
        implicitHeight: bodyCol.implicitHeight + 70
        height: implicitHeight
        Text {
            id: head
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
        Text {
            anchors.left: parent.left
            anchors.leftMargin: 32
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Settings")
            color: Theme.text
            font.pixelSize: 22
            font.weight: Font.DemiBold
        }
        Text {
            anchors.right: parent.right
            anchors.rightMargin: 32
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
                    activeFocusOnTab: true
                    Accessible.role: Accessible.Button
                    Accessible.onPressAction: page.jumpTo(navItem.modelData.id)
                    Accessible.name: modelData.label
                    Keys.onReturnPressed: page.jumpTo(modelData.id)
                    Keys.onSpacePressed: page.jumpTo(modelData.id)
                    Text {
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

            Section {
                sectionId: "appearance"
                title: qsTr("Appearance")
                Note { text: qsTr("Near-black gallery. The viewer backdrop is a blurred, dimmed rendition of the current image.") }
                SettingRow {
                    label: qsTr("Interface sounds")
                    hint: qsTr("Restrained sounds for completed add, move and delete actions")
                    PbSwitch {
                        checked: Prefs.interfaceSounds
                        Accessible.name: qsTr("Interface sounds")
                        onToggled: { Prefs.interfaceSounds = checked; page.flashSaved(); }
                    }
                }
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
                Note { text: qsTr("Videos play on first open, with sound unless they were muted, and loop at the end. Volume and mute stay with the player.") }
            }

            Section {
                sectionId: "downloads"
                title: qsTr("Downloads")
                Note { text: qsTr("Saving one image downloads the original file. A selection of originals downloads as one ZIP.") }
                SettingRow {
                    label: qsTr("Download folder")
                    hint: Downloads.directory
                    Item { width: 1; height: 1 }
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
                    }
                }
            }

            Section {
                sectionId: "account"
                title: qsTr("Account")
                SettingRow {
                    label: qsTr("Server")
                    hint: qsTr("Address of the Panbooru server")
                    RowLayout {
                        spacing: 8
                        PbTextField {
                            id: serverField
                            Layout.preferredWidth: 240
                            text: Api.serverUrl
                            Accessible.name: qsTr("Server URL")
                            onAccepted: applyServer.clicked()
                        }
                        PbButton {
                            id: applyServer
                            text: qsTr("Apply")
                            enabled: serverField.text.trim() !== "" && serverField.text.trim() !== Api.serverUrl
                            onClicked: Api.serverUrl = serverField.text.trim()
                        }
                    }
                }
                Text {
                    Layout.topMargin: 8
                    text: qsTr("Change password")
                    color: Theme.text
                    font.weight: Font.Medium
                }
                ColumnLayout {
                    spacing: 8
                    PbTextField { id: curPw; Layout.preferredWidth: 280; echoMode: TextInput.Password; placeholderText: qsTr("Current password"); Accessible.name: placeholderText }
                    PbTextField { id: newPw; Layout.preferredWidth: 280; echoMode: TextInput.Password; placeholderText: qsTr("New password (12+ characters)"); Accessible.name: placeholderText }
                    PbTextField { id: confPw; Layout.preferredWidth: 280; echoMode: TextInput.Password; placeholderText: qsTr("Confirm new password"); Accessible.name: placeholderText
                        onAccepted: changePw.clicked() }
                    RowLayout {
                        spacing: 12
                        PbButton {
                            id: changePw
                            text: qsTr("Change password")
                            enabled: curPw.text.length > 0 && newPw.text.length > 0
                            onClicked: page.changePassword(curPw, newPw, confPw)
                        }
                        Text {
                            text: page.passwordError !== "" ? page.passwordError : page.passwordSaved ? qsTr("Password changed") : ""
                            color: page.passwordError !== "" ? Theme.red : Theme.green
                            font.pixelSize: 12
                            Accessible.role: Accessible.AlertMessage
                        }
                    }
                }
                SettingRow {
                    label: qsTr("Sign out")
                    hint: qsTr("Releases this workspace and returns to the sign-in page")
                    PbButton { text: qsTr("Sign out"); onClicked: page.signOut() }
                }
            }

            Section {
                sectionId: "gelbooru"
                title: qsTr("Gelbooru connection")
                Text {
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
                        placeholderText: page.credConfigured ? qsTr("Enter to replace") : qsTr("User ID")
                        inputMethodHints: Qt.ImhDigitsOnly | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
                        Accessible.name: qsTr("Gelbooru user ID")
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
                            echoMode: showKey.checked ? TextInput.Normal : TextInput.Password
                            placeholderText: page.credConfigured ? qsTr("Enter to replace") : qsTr("API key")
                            inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                            Accessible.name: qsTr("Gelbooru API key")
                            onTextChanged: if (text === "") showKey.checked = false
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
                        text: page.validating ? qsTr("Validating…") : qsTr("Validate")
                        variant: "primary"
                        enabled: !page.validating && /^\d+$/.test(userIdField.text.trim()) && apiKeyField.text.length > 0
                        onClicked: page.validate(userIdField, apiKeyField)
                    }
                }

                Text {
                    Layout.topMargin: 18
                    text: qsTr("Import favorites")
                    color: Theme.text
                    font.weight: Font.Medium
                }
                Note { text: qsTr("Adds every favorite of a Gelbooru account to Favorites. It runs on the server as a background task.") }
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
                        percent: modelData.percent
                        detail: modelData.state === "failed" ? "" : modelData.detail
                        error: modelData.state === "failed" ? modelData.failure : ""
                        errorTail: modelData.state === "failed" ? qsTr("%1 before it stopped.").arg(modelData.failedCount) : ""
                        actions: modelData.state === "failed"
                            ? [{ id: "retry", label: qsTr("Retry") }, { id: "dismiss", label: qsTr("Dismiss") }]
                            : modelData.state === "paused"
                            ? [{ id: "resume", label: qsTr("Resume") }, { id: "cancel", label: qsTr("Cancel"), quiet: true }]
                            : [{ id: "pause", label: qsTr("Pause") }, { id: "cancel", label: qsTr("Cancel"), quiet: true }]
                        onAction: id => Library.importAction(modelData.id, id)
                    }
                }
            }
        }
    }

    // ---------- state and actions ----------
    property bool credConfigured: false
    property string credStatus: ""
    property bool credStatusError: false
    property bool validating: false
    property bool importing: false
    property string importError: ""
    property string passwordError: ""
    property bool passwordSaved: false
    readonly property var favoriteTasks: (Library.tasks.imports || []).filter(t => t.source === "gelbooru-favorites")
    readonly property bool favoriteRunning: favoriteTasks.some(t => t.state === "queued" || t.state === "leased" || t.state === "paused")

    onParamsChanged: if (params && params.section) Qt.callLater(function () { page.jumpTo(page.params.section); })

    Component.onCompleted: {
        Api.callQuiet("GET", "/api/settings/gelbooru", undefined, function (r) {
            if (!r.ok || !r.data) return;
            page.credConfigured = !!r.data.configured;
            if (r.data.unavailable) {
                page.credStatus = qsTr("Master key is unavailable");
                page.credStatusError = true;
            } else if (page.credConfigured) {
                page.credStatus = qsTr("Credentials saved");
            }
        });
        Library.refreshJobs();
    }

    function validate(userField, keyField) {
        if (validating) return;
        validating = true;
        credStatus = "";
        // Never log the body: it carries the user id and API key.
        Api.call("POST", "/api/settings/gelbooru/validate",
                 { userId: userField.text.trim(), apiKey: keyField.text }, function (r) {
            page.validating = false;
            if (!r.ok) {
                page.credStatus = r.message || qsTr("Validation failed");
                page.credStatusError = true;
                return;
            }
            keyField.text = "";
            userField.text = "";
            page.credConfigured = true;
            page.credStatus = qsTr("Credentials saved");
            page.credStatusError = false;
        });
    }

    function importFavorites(accountId) {
        // Only ever called from the Import button.
        importing = true;
        importError = "";
        Api.call("POST", "/api/library/gelbooru-favorite-imports", { userId: accountId }, function (r) {
            page.importing = false;
            if (!r.ok) {
                page.importError = r.message || qsTr("The import could not be started.");
                return;
            }
            Library.refreshJobs();
        });
    }

    function changePassword(cur, next, conf) {
        passwordError = "";
        passwordSaved = false;
        if (next.text.length < 12) { passwordError = qsTr("Password must be at least 12 characters"); return; }
        if (next.text !== conf.text) { passwordError = qsTr("New passwords do not match"); return; }
        Api.call("POST", "/api/auth/password", { currentPassword: cur.text, newPassword: next.text }, function (r) {
            if (!r.ok) { page.passwordError = r.message || qsTr("Could not change password"); return; }
            cur.text = ""; next.text = ""; conf.text = "";
            page.passwordSaved = true;
        });
    }

    function signOut() {
        const finish = function () {
            Api.call("POST", "/api/auth/logout", undefined, function () {
                Api.clearSession();
                Router.reset("login");
            });
        };
        if (Workspace.phase === "ready") {
            // Release the workspace lease while the session is still valid.
            Workspace.switchWorkspace();
            signOutTimer.start();
        } else {
            finish();
        }
    }
    Timer {
        id: signOutTimer
        interval: 1500
        onTriggered: {
            Api.call("POST", "/api/auth/logout", undefined, function () {
                Api.clearSession();
                Router.reset("login");
            });
        }
    }
    Connections {
        target: Workspace
        function onPhaseChanged() {
            if (signOutTimer.running && Workspace.phase === "picker") {
                signOutTimer.stop();
                signOutTimer.triggered();
            }
        }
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
            Text { width: parent.width; text: sc.label; color: Theme.text; font.pixelSize: Theme.fontSize }
            Text { width: parent.width; text: sc.detail; color: Theme.textMuted; font.pixelSize: 11; wrapMode: Text.Wrap }
            Text {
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
                    anchors.centerIn: parent
                    text: sc.capturing ? qsTr("Press keys…") : (sc.chordList.length ? sc.chordList.map(c => c.text).join("  /  ") : qsTr("Unassigned"))
                    color: sc.chordList.length || sc.capturing ? Theme.text : Theme.textFaint
                    font.pixelSize: 12
                }
                HoverHandler { id: capHover; cursorShape: Qt.PointingHandCursor }
                TapHandler { onTapped: sc.capturing ? sc.stopCapture() : sc.startCapture() }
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

        function startCapture() { conflictId = ""; capturing = true; capture.forceActiveFocus(); Layers.push(sc, stopCapture); }
        function stopCapture() { capturing = false; Layers.remove(sc); }
    }
}
