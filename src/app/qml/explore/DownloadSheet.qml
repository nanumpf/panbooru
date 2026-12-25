import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Panbooru

// The download sheet (docs/features/search-downloads.md): every post of a search or saved search
// into a folder outside the library. `openWith(request, name, samplePosts)`; `request` is the
// query body (source, query, rating, media, posted bounds, excluded ids), `samplePosts` the first
// posts the view has loaded (for the file name preview). Download starts it and closes; a
// failure stays in the sheet.
PbDialog {
    id: root

    property var request: ({})
    property string name: ""
    property var samplePosts: []

    property string folder: ""
    property int existing: 0
    property var names: ({ ok: true, names: [], unique: true, error: "" })
    property string startError: ""
    property bool starting: false

    readonly property string defaultTemplate: "{id}.{ext}"
    readonly property string parentFolder: {
        const saved = Prefs.get("searchDownload/parent", "");
        return saved ? String(saved) : Downloads.directory;
    }

    title: qsTr("Download “%1”").arg(name)
    dialogWidth: 560
    confirmText: qsTr("Download")
    manualConfirm: true
    confirmEnabled: !starting && names.ok && folder !== "" && (!newestOnly.checked || limitField.value > 0)
    initialFocus: templateField

    function openWith(body, title, posts) {
        request = body || {};
        name = title || "";
        samplePosts = (posts || []).slice(0, 3);
        startError = "";
        starting = false;
        existing = 0;
        templateField.text = String(Prefs.get("searchDownload/template", defaultTemplate) || defaultTemplate);
        const kinds = String(Prefs.get("searchDownload/sidecars", "json")).split(",");
        jsonBox.checked = kinds.indexOf("json") >= 0;
        xmpBox.checked = kinds.indexOf("xmp") >= 0;
        textBox.checked = kinds.indexOf("txt") >= 0;
        const embed = Prefs.get("searchDownload/embed", true);
        embedBox.checked = !(embed === false || embed === "false");
        const videos = Prefs.get("searchDownload/videos", true);
        videosBox.checked = !(videos === false || videos === "false");
        newestOnly.checked = false;
        folder = controller.folderFor(parentFolder, name);
        refreshNames();
        refreshExisting();
        open();
    }

    /// Sample posts that came after the sheet was opened.
    function setSamples(posts) {
        samplePosts = (posts || []).slice(0, 3);
        refreshNames();
    }

    function requestBody() {
        const b = Object.assign({}, request);
        b.videos = videosBox.checked;
        b.folder = folder;
        return b;
    }
    // How many posts the chosen folder's manifest already lists.
    function refreshExisting() {
        const asked = folder;
        controller.preview(requestBody(), function (r) {
            if (asked !== root.folder)
                return;
            root.existing = r.ok ? r.existing : 0;
        });
    }
    function refreshNames() {
        const text = templateField.text;
        names = controller.previewNames(text, samplePosts);
        if (names.ok)
            controller.previewNamesAsync(text, samplePosts, request.booru || "", function (r) {
                if (templateField.text === text)
                    root.names = r;
            });
    }
    function sidecars() {
        const out = [];
        if (jsonBox.checked) out.push("json");
        if (xmpBox.checked) out.push("xmp");
        if (textBox.checked) out.push("txt");
        return out;
    }

    onConfirmRequested: {
        const b = requestBody();
        b.name = name;
        b.template = templateField.text.trim() || defaultTemplate;
        b.sidecars = sidecars();
        b.embed = embedBox.checked;
        b.limit = newestOnly.checked ? limitField.value : 0;
        Prefs.set("searchDownload/template", b.template);
        Prefs.set("searchDownload/sidecars", b.sidecars.join(","));
        Prefs.set("searchDownload/videos", b.videos);
        Prefs.set("searchDownload/embed", b.embed);
        startError = "";
        starting = true;
        controller.start(b);
    }

    SearchDownloadsController {
        id: controller
        onStarted: view => {
            root.starting = false;
            Library.refreshJobs();
            root.accept();
        }
        onStartFailed: message => {
            root.starting = false;
            root.startError = message;
        }
    }

    FolderDialog {
        id: folderDialog
        title: qsTr("Choose where to put the download")
        onAccepted: {
            const parent = String(selectedFolder);
            const local = decodeURIComponent(parent.replace(/^file:\/\//, ""));
            Prefs.set("searchDownload/parent", local);
            root.folder = controller.folderFor(selectedFolder, root.name);
            root.refreshExisting();
        }
    }

    component Label: Text {
        textFormat: Text.PlainText
        // Above its control in the phone layout, else beside it.
        Layout.alignment: Shell.compact ? Qt.AlignTop | Qt.AlignLeft : Qt.AlignTop | Qt.AlignRight
        Layout.topMargin: Shell.compact ? 8 : 6
        color: Theme.textDim
        font.pixelSize: Theme.fontSize
        font.family: Theme.fontFamily
    }
    component Faint: Text {
        textFormat: Text.PlainText
        Layout.fillWidth: true
        color: Theme.textDim
        opacity: 0.8
        font.pixelSize: Theme.fontSize - 1
        font.family: Theme.fontFamily
        wrapMode: Text.Wrap
    }

    ColumnLayout {
        width: parent ? parent.width : 500
        spacing: 14

        GridLayout {
            Layout.fillWidth: true
            columns: Shell.compact ? 1 : 2
            columnSpacing: 14
            rowSpacing: Shell.compact ? 4 : 14

            Label { text: qsTr("File names") }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 4
                PbTextField {
                    id: templateField
                    Layout.fillWidth: true
                    placeholderText: root.defaultTemplate
                    error: !root.names.ok
                    onTextEdited: root.refreshNames()
                    Accessible.name: qsTr("File name template")
                }
                Faint { text: "{id} {md5} {ext} {rating} {score} {width} {height} {artist} {character} {copyright} {meta} {general}" }
                Repeater {
                    model: root.names.ok ? root.names.names : []
                    delegate: Text {
                        textFormat: Text.PlainText
                        required property string modelData
                        Layout.fillWidth: true
                        text: modelData
                        elide: Text.ElideMiddle
                        color: Theme.text
                        font.pixelSize: Theme.fontSize
                        font.family: Theme.fontFamily
                    }
                }
                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: !root.names.ok ? root.names.error
                          : root.names.unique ? qsTr("✓ Names are unique")
                          : qsTr("Without {id} or {md5} names can repeat; “ (2)” is added")
                    color: !root.names.ok ? Theme.red : root.names.unique ? Theme.green : Theme.yellow
                    font.pixelSize: Theme.fontSize - 1
                    font.family: Theme.fontFamily
                }
            }

            Label { text: qsTr("Tag files") }
            ColumnLayout {
                Layout.fillWidth: Shell.compact
                spacing: 6
                RowLayout {
                    spacing: 16
                    PbCheckBox { id: jsonBox; text: qsTr("JSON"); checked: true }
                    PbCheckBox { id: xmpBox; text: qsTr("XMP") }
                    PbCheckBox { id: textBox; text: qsTr("Text") }
                }
                // Photos and similar apps read keywords only from inside the file.
                PbCheckBox {
                    id: embedBox
                    Layout.fillWidth: Shell.compact
                    text: qsTr("Embed tags in JPEG, PNG, GIF and MP4 files")
                    checked: true
                }
            }

            Label { text: qsTr("Limit") }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 4
                RowLayout {
                    spacing: 8
                    PbCheckBox {
                        id: newestOnly
                        text: qsTr("Only the newest")
                    }
                    PbTextField {
                        id: limitField
                        readonly property int value: parseInt(text, 10) > 0 ? parseInt(text, 10) : 0
                        enabled: newestOnly.checked
                        Layout.preferredWidth: 80
                        text: "500"
                        inputMethodHints: Qt.ImhDigitsOnly
                        validator: IntValidator { bottom: 1 }
                        Accessible.name: qsTr("Number of posts")
                    }
                    Text {
                        text: qsTr("posts")
                        opacity: newestOnly.checked ? 1 : 0.5
                        color: Theme.text
                        font.pixelSize: Theme.fontSize
                        font.family: Theme.fontFamily
                    }
                }
            }

            Label { text: qsTr("Videos") }
            PbCheckBox {
                id: videosBox
                text: qsTr("Include videos")
                checked: true
            }

            Label { text: qsTr("Folder") }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 4
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 10
                    Text {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        text: controller.displayFolder(root.folder)
                        elide: Text.ElideMiddle
                        color: Theme.text
                        font.pixelSize: Theme.fontSize
                        font.family: Theme.fontFamily
                    }
                    PbButton {
                        text: qsTr("Change…")
                        onClicked: folderDialog.open()
                    }
                }
                Faint {
                    visible: root.existing > 0
                    text: root.existing === 1 ? qsTr("This folder already holds 1 downloaded post; it is skipped")
                          : qsTr("This folder already holds %1 downloaded posts; they are skipped").arg(root.existing)
                }
            }
        }

        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            visible: root.startError !== ""
            text: root.startError
            wrapMode: Text.Wrap
            color: Theme.red
            font.pixelSize: Theme.fontSize
            font.family: Theme.fontFamily
        }
    }
}
