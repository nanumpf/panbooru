import QtQuick
import QtQuick.Layouts
import Panbooru

// Settings' Image lookup section body (SettingsPage puts it in its "image-lookup" Section): what
// "Find on Gelbooru" sends where, and the SauceNAO key. A stored key is never shown, and saving
// one doesn't try it, since that could use up a search.
ColumnLayout {
    id: section

    /// The words a settings search finds this section by (SettingsPage's Section reads it).
    readonly property string searchText: qsTr("Image lookup") + " " + about.text + " " + qsTr("SauceNAO key")
    property string error: ""
    signal saved()

    Layout.fillWidth: true
    spacing: 4

    onVisibleChanged: if (visible) ImageLookup.refreshKey()
    Component.onCompleted: if (visible) ImageLookup.refreshKey()

    function save() {
        const key = field.text.trim();
        if (key === "")
            return;
        error = "";
        ImageLookup.saveKey(key);
    }

    Connections {
        target: ImageLookup
        function onKeyStored() {
            field.text = "";
            section.saved();
        }
        function onKeyFailed(message) { section.error = message + "."; }
    }

    Text {
        id: about
        textFormat: Text.PlainText
        Layout.fillWidth: true
        Layout.bottomMargin: 8
        text: (Shell.compact ? qsTr("Find on Gelbooru, in the menu of a post from another booru, finds its Gelbooru post.")
                             : qsTr("Drop or paste an image to find its Gelbooru post."))
              + " " + qsTr("If Gelbooru doesn't have the exact file, a small copy goes to SauceNAO, a separate service. Without a key, no image is sent.")
        color: Theme.textMuted
        font.pixelSize: Theme.fontSize
        wrapMode: Text.Wrap
        lineHeight: 1.35
    }

    GridLayout {
        Layout.fillWidth: true
        columns: Shell.compact ? 1 : 2
        columnSpacing: 16
        rowSpacing: 8
        Column {
            Layout.fillWidth: true
            spacing: 2
            Text {
                textFormat: Text.PlainText
                width: parent.width
                text: qsTr("SauceNAO key")
                color: Theme.text
                font.pixelSize: Theme.fontSize
            }
            Text {
                objectName: "sauceKeyState"
                textFormat: Text.PlainText
                width: parent.width
                text: ImageLookup.keyUnreadable ? qsTr("The saved key could not be read")
                    : !ImageLookup.keySaved ? qsTr("No key saved")
                    : ImageLookup.searchesLeft < 0 ? qsTr("Key saved")
                    : ImageLookup.searchesLeft === 1 ? qsTr("Key saved. 1 search left today")
                    : qsTr("Key saved. %1 searches left today").arg(ImageLookup.searchesLeft)
                color: Theme.textMuted
                font.pixelSize: 11
                wrapMode: Text.Wrap
            }
        }
        RowLayout {
            Layout.fillWidth: Shell.compact
            spacing: 8
            PbTextField {
                id: field
                objectName: "sauceKeyField"
                Layout.preferredWidth: 220
                Layout.fillWidth: Shell.compact
                echoMode: TextInput.Password
                inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                placeholderText: ImageLookup.keySaved ? qsTr("Enter to replace") : qsTr("Key")
                error: section.error !== ""
                Accessible.name: qsTr("SauceNAO key")
                onTextEdited: section.error = ""
                onAccepted: section.save()
            }
            PbButton {
                objectName: "sauceKeySave"
                text: qsTr("Save")
                enabled: field.text.trim() !== ""
                onClicked: section.save()
            }
            PbButton {
                objectName: "sauceKeyRemove"
                visible: ImageLookup.keySaved
                text: qsTr("Remove")
                variant: "quiet"
                onClicked: {
                    section.error = "";
                    ImageLookup.removeKey();
                }
            }
            PbButton {
                visible: ImageLookup.keyUnreadable
                text: qsTr("Retry")
                variant: "quiet"
                onClicked: ImageLookup.refreshKey(true)
            }
        }
    }
    Text {
        textFormat: Text.PlainText
        visible: section.error !== ""
        Layout.fillWidth: true
        text: section.error
        color: Theme.red
        font.pixelSize: 12
        wrapMode: Text.Wrap
        Accessible.role: Accessible.AlertMessage
    }
    PbButton {
        Layout.topMargin: 6
        text: qsTr("Get a key from SauceNAO")
        iconName: "external"
        onClicked: ImageLookup.openKeyPage()
    }
}
