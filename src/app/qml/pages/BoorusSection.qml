import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Panbooru

// Settings' Boorus section body (SettingsPage puts it in its "boorus" Section). One row per booru
// (BoorusController.boorus): icon, name, "Default" or "Make default", the on/off switch (off
// for the default), and a disclosure with its credentials (Gelbooru's, with "Import favorites",
// and those of a booru that needs a key; the same fields as ever, a stored key is never shown)
// and Remove (not for Gelbooru or the default). Below, "Add booru": an address; the key fields
// appear only once the site asked for a key. A safe workspace says first that it searches
// Gelbooru only.
ColumnLayout {
    id: section

    /// The words a settings search finds this section by (SettingsPage's Section reads it).
    readonly property string searchText: {
        const names = (BoorusController.boorus || []).map(b => b.name).join(" ");
        return names + " " + qsTr("Add booru") + " " + qsTr("Booru address") + " "
            + qsTr("Make default") + " " + qsTr("User ID") + " " + qsTr("API key") + " "
            + qsTr("Import favorites");
    }

    // ---- add form state ----
    property bool keyRequired: false
    property bool adding: false
    property string addError: ""
    property string removeId: ""

    Layout.fillWidth: true
    spacing: 4

    function addBooru() {
        if (BoorusController.busy || addressField.text.trim() === "")
            return;
        addError = "";
        adding = true;
        BoorusController.add(addressField.text.trim(),
                             keyRequired ? addKeys.userId.trim() : "",
                             keyRequired ? addKeys.apiKey.trim() : "");
    }

    Connections {
        target: BoorusController
        function onAdded(id) {
            section.adding = false;
            section.keyRequired = false;
            section.addError = "";
            addressField.text = "";
            addKeys.clear();
        }
        function onKeyRequired() {
            section.adding = false;
            section.keyRequired = true;
        }
        function onFailed(message) {
            if (section.adding) {
                section.adding = false;
                section.addError = message;
            } else {
                // "info" is the toasts' failure tone (the other one is "success").
                Toasts.show(message, { tone: "info" });
            }
        }
    }

    Text {
        textFormat: Text.PlainText
        objectName: "gelbooruOnlyNote"
        visible: BoorusController.gelbooruOnly
        Layout.fillWidth: true
        Layout.bottomMargin: 8
        text: qsTr("%1 is a safe workspace, so it searches Gelbooru only.").arg(Workspace.currentName)
        color: Theme.textMuted
        font.pixelSize: Theme.fontSize
        wrapMode: Text.Wrap
    }

    // One row per booru, kept by id: a change of a booru must not rebuild the rows, which hold
    // what is being typed and which details are open.
    ListModel { id: rows }
    function syncRows() {
        const ids = BoorusController.boorus.map(b => b.id);
        for (let i = rows.count - 1; i >= 0; --i)
            if (!ids.includes(rows.get(i).booruId))
                rows.remove(i);
        for (let i = 0; i < ids.length; ++i) {
            let at = i;
            while (at < rows.count && rows.get(at).booruId !== ids[i])
                ++at;
            if (at === rows.count)
                rows.insert(i, { booruId: ids[i] });
            else if (at !== i)
                rows.move(at, i, 1);
        }
    }
    Component.onCompleted: syncRows()
    Connections {
        target: BoorusController
        function onBoorusChanged() { section.syncRows(); }
    }
    Repeater {
        model: rows
        delegate: BooruRow {
            required property string booruId
            Layout.fillWidth: true
            booru: BoorusController.boorus.find(b => b.id === booruId)
                   || ({ id: booruId, name: "" }) // just removed: this row goes too
        }
    }

    Text {
        textFormat: Text.PlainText
        Layout.topMargin: 18
        text: qsTr("Add booru")
        color: Theme.text
        font.weight: Font.Medium
    }
    RowLayout {
        Layout.fillWidth: Shell.compact
        spacing: 8
        PbTextField {
            id: addressField
            Layout.preferredWidth: 320
            Layout.fillWidth: Shell.compact
            placeholderText: qsTr("Booru address")
            inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
            enabled: !BoorusController.busy
            error: section.addError !== ""
            Accessible.name: qsTr("Booru address")
            onTextEdited: {
                section.addError = "";
                // Another address: the key the last one asked for no longer applies.
                if (section.keyRequired) {
                    section.keyRequired = false;
                    addKeys.clear();
                }
            }
            onAccepted: section.addBooru()
        }
        PbButton {
            text: qsTr("Add")
            enabled: !BoorusController.busy && addressField.text.trim() !== ""
            onClicked: section.addBooru()
        }
        Spinner {
            visible: BoorusController.busy
            running: visible
            size: 18
        }
    }
    Text {
        textFormat: Text.PlainText
        visible: section.addError !== ""
        Layout.fillWidth: true
        text: section.addError
        color: Theme.red
        font.pixelSize: 12
        elide: Text.ElideRight
        Accessible.role: Accessible.AlertMessage
    }
    KeyFields {
        id: addKeys
        visible: section.keyRequired
        booruName: addressField.text.trim()
        busy: BoorusController.busy
        onEdited: section.addError = ""
        // Only fills the fields: adding stores a new booru, so that takes a press of Add.
        onPasted: whole => section.addError = whole ? "" : pasteWholeLine
        onSubmitted: section.addBooru()
    }

    ConfirmDialog {
        id: confirmRemove
        readonly property var entry: BoorusController.entry(section.removeId)
        title: qsTr("Remove %1?").arg(entry.name || section.removeId)
        message: qsTr("Saved posts stay in your library.")
        confirmText: qsTr("Remove")
        confirmEnabled: !BoorusController.busy
        danger: true
        onAccepted: BoorusController.remove(section.removeId)
    }

    // ---- pieces ----

    // Label (and hint) at the left, the control at the right: SettingsPage's SettingRow.
    component FieldRow: Item {
        id: fr
        property string label
        property string hint
        default property alias control: holder.data
        Layout.fillWidth: true
        implicitHeight: Shell.compact ? textCol.implicitHeight + (holder.height > 0 ? 8 + holder.height : 0) + 16
                                      : Math.max(44, textCol.implicitHeight + 16)
        Column {
            id: textCol
            width: Shell.compact ? parent.width : holder.x - 16
            y: Shell.compact ? 8 : Theme.centred(parent.height, height)
            spacing: 2
            Text { textFormat: Text.PlainText; width: parent.width; text: fr.label; color: Theme.text; font.pixelSize: Theme.fontSize; wrapMode: Text.Wrap }
            Text { textFormat: Text.PlainText; width: parent.width; visible: fr.hint !== ""; text: fr.hint; color: Theme.textMuted; font.pixelSize: 11; wrapMode: Text.Wrap }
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

    // User ID and API key, as Settings always had them. Never filled from what is stored.
    component KeyFields: ColumnLayout {
        id: kf
        property string booruName
        property bool busy: false
        property bool configured: false
        property alias userId: userIdField.text
        property alias apiKey: apiKeyField.text
        readonly property bool complete: /^\d+$/.test(userIdField.text.trim()) && apiKeyField.text.length > 0
        readonly property string pasteWholeLine:
            qsTr("Paste the whole “&api_key=…&user_id=…” line from %1's account options.").arg(booruName)
        signal edited()
        /// The site's "&api_key=…&user_id=…" line went into a field: `whole` when it had both
        /// values, which then fill both fields.
        signal pasted(bool whole)
        signal submitted()
        Layout.fillWidth: true
        spacing: 4

        function clear() {
            userIdField.text = "";
            apiKeyField.text = "";
        }
        function fill(user, key) {
            userIdField.text = user;
            apiKeyField.text = key;
        }
        function take(text) {
            if (!line.looksLikeCredentials(text)) {
                edited();
                return;
            }
            const r = line.parseCredentials(text);
            if (r.ok)
                fill(r.userId, r.apiKey);
            pasted(r.ok);
        }

        SettingsController { id: line } // only splits that line

        FieldRow {
            label: qsTr("User ID")
            hint: qsTr("Stored credentials are never shown")
            PbTextField {
                id: userIdField
                width: Shell.compact ? parent.width : 240
                enabled: !kf.busy
                placeholderText: kf.configured ? qsTr("Enter to replace") : qsTr("User ID")
                inputMethodHints: Qt.ImhDigitsOnly | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
                Accessible.name: qsTr("%1 user ID").arg(kf.booruName)
                onTextChanged: kf.take(text)
                onAccepted: kf.submitted()
            }
        }
        FieldRow {
            label: qsTr("API key")
            hint: qsTr("Validated before it is saved. The stored key cannot be viewed")
            RowLayout {
                width: Shell.compact ? parent.width : implicitWidth
                spacing: 6
                PbTextField {
                    id: apiKeyField
                    Layout.preferredWidth: 240
                    Layout.fillWidth: Shell.compact
                    enabled: !kf.busy
                    echoMode: showKey.checked ? TextInput.Normal : TextInput.Password
                    placeholderText: kf.configured ? qsTr("Enter to replace") : qsTr("API key")
                    inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                    Accessible.name: qsTr("%1 API key").arg(kf.booruName)
                    onTextChanged: {
                        if (text === "") showKey.checked = false;
                        kf.take(text);
                    }
                    onAccepted: kf.submitted()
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
    }

    // A booru's stored credentials: status, the key fields and Validate. Only `validate`
    // replaces them, and only after the booru accepted them; typing changes nothing stored.
    component CredentialFields: ColumnLayout {
        id: cf
        property string booru
        property string booruName
        /// Gelbooru: its favorites import follows the fields.
        property bool withImport: false
        /// As BoorusController lists the booru. One that is switched off can't check a key.
        property bool booruEnabled: true
        property bool booruConfigured: false
        readonly property string unreadable:
            qsTr("The keychain could not be read, so %1 requests are not authenticated. Allow access and reopen Settings.").arg(booruName)
        property string credStatus: ""
        property bool credStatusError: false
        readonly property bool credBusy: settings.validating || settings.saving
        Layout.fillWidth: true
        spacing: 4

        SettingsController {
            id: settings
            booru: cf.booru
            onStateChanged: {
                if (unavailable) {
                    cf.credStatus = cf.unreadable;
                    cf.credStatusError = true;
                    return;
                }
                if (cf.credStatus === cf.unreadable)
                    cf.credStatus = "";
                if (configured && cf.credStatus === "") {
                    cf.credStatus = qsTr("Credentials saved");
                    cf.credStatusError = false;
                }
            }
            onCredentialsValidated: {
                keys.clear();
                cf.credStatus = qsTr("Credentials saved");
                cf.credStatusError = false;
            }
            onValidationFailed: message => {
                const base = message || qsTr("Validation failed");
                cf.credStatus = configured ? qsTr("%1. The saved credentials were kept.").arg(base.replace(/\.$/, "")) : base;
                cf.credStatusError = true;
            }
            onSaveFailed: message => {
                cf.credStatus = message || qsTr("Credentials could not be stored");
                cf.credStatusError = true;
            }
            onClearFailed: message => {
                cf.credStatus = message || qsTr("Credentials could not be removed");
                cf.credStatusError = true;
            }
            onImportStarted: Library.refreshJobs()
        }
        Component.onCompleted: settings.refresh()
        onBooruConfiguredChanged: settings.refresh() // e.g. the keychain was read meanwhile

        function validate() {
            if (credBusy || !booruEnabled || !keys.complete) return;
            credStatus = "";
            settings.validate(keys.userId.trim(), keys.apiKey.trim());
        }

        Text {
            textFormat: Text.PlainText
            visible: cf.credStatus !== ""
            Layout.fillWidth: Shell.compact
            wrapMode: Shell.compact ? Text.Wrap : Text.NoWrap
            text: cf.credStatus
            color: cf.credStatusError ? Theme.red : Theme.green
            font.pixelSize: Theme.fontSize
            Accessible.role: Accessible.AlertMessage
        }
        KeyFields {
            id: keys
            booruName: cf.booruName
            busy: cf.credBusy
            configured: settings.configured
            enabled: cf.booruEnabled
            // The whole line also starts validation; nothing is stored unless that succeeds.
            onPasted: whole => {
                cf.credStatus = whole ? "" : pasteWholeLine;
                cf.credStatusError = !whole;
                if (whole)
                    Qt.callLater(cf.validate);
            }
            onSubmitted: cf.validate()
        }
        RowLayout {
            Layout.topMargin: 6
            PbButton {
                text: settings.validating ? qsTr("Validating…") : settings.saving ? qsTr("Saving…") : qsTr("Validate")
                variant: "primary"
                enabled: !cf.credBusy && cf.booruEnabled && keys.complete
                onClicked: cf.validate()
            }
        }
        Loader {
            Layout.fillWidth: true
            active: cf.withImport
            visible: active
            sourceComponent: FavoritesImport { controller: settings; booruEnabled: cf.booruEnabled }
        }
    }

    // Gelbooru's favorites import, under its credentials.
    component FavoritesImport: ColumnLayout {
        id: fi
        required property SettingsController controller
        /// Gelbooru's switch: one that is off is not asked for its favorites.
        property bool booruEnabled: true
        property string importError: ""
        readonly property bool credConfigured: controller.configured
        readonly property var favoriteTasks: (Library.tasks.imports || []).filter(t => t.source === "gelbooru-favorites")
        readonly property bool favoriteRunning: favoriteTasks.some(t => t.state === "queued" || t.state === "leased" || t.state === "paused")
        Layout.fillWidth: true
        spacing: 4

        Connections {
            target: fi.controller
            function onImportFailed(message) { fi.importError = message || qsTr("The import could not be started."); }
        }

        Text {
            Layout.topMargin: 18
            text: qsTr("Import favorites")
            color: Theme.text
            font.weight: Font.Medium
        }
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            text: qsTr("Adds every favorite of a Gelbooru account to Favorites. It runs as a background task.")
            color: Theme.textMuted
            font.pixelSize: Theme.fontSize
            wrapMode: Text.Wrap
            lineHeight: 1.35
        }
        RowLayout {
            Layout.fillWidth: Shell.compact
            spacing: 8
            PbTextField {
                id: favAccount
                Layout.preferredWidth: 200
                Layout.fillWidth: Shell.compact
                placeholderText: qsTr("User ID")
                inputMethodHints: Qt.ImhDigitsOnly | Qt.ImhSensitiveData
                enabled: fi.booruEnabled && fi.credConfigured && !fi.favoriteRunning
                Accessible.name: qsTr("Gelbooru account to import favorites from")
            }
            PbButton {
                text: fi.controller.importing ? qsTr("Starting…") : fi.favoriteRunning ? qsTr("Importing…") : qsTr("Import")
                enabled: fi.booruEnabled && fi.credConfigured && /^\d+$/.test(favAccount.text.trim()) && !fi.controller.importing && !fi.favoriteRunning
                onClicked: {
                    // Only ever called from the Import button.
                    fi.importError = "";
                    fi.controller.importFavorites(favAccount.text.trim());
                }
            }
        }
        Text {
            visible: !fi.credConfigured
            Layout.fillWidth: Shell.compact
            wrapMode: Shell.compact ? Text.Wrap : Text.NoWrap
            text: qsTr("Validate Gelbooru credentials above to import favorites.")
            color: Theme.textMuted
            font.pixelSize: 12
        }
        Text {
            textFormat: Text.PlainText
            visible: fi.importError !== ""
            Layout.fillWidth: Shell.compact
            wrapMode: Shell.compact ? Text.Wrap : Text.NoWrap
            text: fi.importError
            color: Theme.red
            font.pixelSize: 12
            Accessible.role: Accessible.AlertMessage
        }
        Repeater {
            // Cards stay through progress updates, but not when Cancel becomes Dismiss (see TaskList).
            model: KeyedListModel {
                key: "key"
                items: fi.favoriteTasks.map(t => Object.assign({ key: t.id + (t.state === "failed" ? " failed" : "") }, t))
            }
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

    component MakeDefault: PbButton {
        property string booruId
        enabled: !BoorusController.busy
        text: qsTr("Make default")
        variant: "quiet"
        implicitHeight: Math.max(30, Theme.touchTarget)
        onClicked: BoorusController.setDefault(booruId)
    }

    // One booru: the row, and its disclosure (open from the start for Gelbooru, whose
    // credentials and import Settings always showed).
    component BooruRow: ColumnLayout {
        id: br
        property var booru: ({})
        readonly property bool isGelbooru: booru.id === "gelbooru"
        readonly property bool hasDetails: isGelbooru || booru.needsKey === true || booru.removable === true
        readonly property bool canBeDefault: booru.enabled === true && booru.isDefault !== true
        property bool expanded: isGelbooru
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            implicitHeight: 44
            spacing: 10

            IconButton {
                objectName: "booruDisclosure"
                opacity: br.hasDetails ? 1 : 0
                enabled: br.hasDetails
                iconName: "chevron-right"
                iconSize: 14
                rotation: br.expanded ? 90 : 0
                label: br.expanded ? qsTr("Hide details") : qsTr("Show details")
                showTooltip: false
                implicitWidth: Math.max(28, Theme.touchTarget); implicitHeight: implicitWidth
                Accessible.name: qsTr("%1 details").arg(br.booru.name)
                onClicked: br.expanded = !br.expanded
            }
            BooruIcon {
                size: 20
                icon: br.booru.icon || ""
                name: br.booru.name || ""
            }
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: br.booru.name || ""
                color: br.booru.enabled ? Theme.text : Theme.textMuted
                font.pixelSize: Theme.fontSize
                elide: Text.ElideRight
                TapHandler { enabled: br.hasDetails; onTapped: br.expanded = !br.expanded }
            }
            Text {
                textFormat: Text.PlainText
                visible: br.booru.isDefault === true
                text: qsTr("Default")
                color: Theme.textMuted
                font.pixelSize: 12
            }
            // Row actions wait while a booru is being added, so a failure is always told where
            // it belongs (the add's under the address field, the others as a toast).
            MakeDefault { booruId: br.booru.id || ""; visible: br.canBeDefault && !Shell.compact }
            PbSwitch {
                checked: br.booru.enabled === true
                enabled: br.booru.isDefault !== true && !BoorusController.busy
                Accessible.name: qsTr("Use %1").arg(br.booru.name)
                onToggled: {
                    BoorusController.setEnabled(br.booru.id, checked);
                    checked = Qt.binding(() => br.booru.enabled === true);
                }
            }
        }

        // Phone layout: a line of its own, under the name.
        MakeDefault {
            booruId: br.booru.id || ""
            visible: br.canBeDefault && Shell.compact
            Layout.leftMargin: 44
        }

        Loader {
            Layout.fillWidth: true
            Layout.leftMargin: Shell.compact ? 12 : 38
            Layout.bottomMargin: 8
            active: br.expanded && br.hasDetails
            visible: active
            sourceComponent: ColumnLayout {
                spacing: 4
                Loader {
                    Layout.fillWidth: true
                    active: br.isGelbooru || br.booru.needsKey === true
                    visible: active
                    sourceComponent: CredentialFields {
                        booru: br.booru.id
                        booruName: br.booru.name
                        withImport: br.isGelbooru
                        booruEnabled: br.booru.enabled === true
                        booruConfigured: br.booru.configured === true
                    }
                }
                PbButton {
                    visible: br.booru.removable === true
                    enabled: !BoorusController.busy
                    Layout.topMargin: 6
                    text: qsTr("Remove")
                    variant: "danger"
                    implicitHeight: Math.max(30, Theme.touchTarget)
                    onClicked: {
                        section.removeId = br.booru.id;
                        confirmRemove.open();
                    }
                }
            }
        }
    }
}
