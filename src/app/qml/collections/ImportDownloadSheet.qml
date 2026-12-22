import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Panbooru

// Import a Panbooru download folder (docs/features/search-downloads.md) into Favorites or an
// album. `choose()` asks for the folder, reads its `.panbooru.json` and opens the sheet; posts
// whose file is missing or changed are skipped, nothing is fetched.
PbDialog {
    id: root

    property url folder
    property var info: ({ ok: false, name: "", posts: 0, existing: 0, missingFiles: 0 })
    property bool importing: false
    property string importError: ""

    title: qsTr("Import “%1”").arg(info.name || qsTr("download"))
    dialogWidth: 480
    confirmText: qsTr("Import")
    manualConfirm: true
    confirmEnabled: !importing && info.ok && (destination.currentIndex === 0 || albumField.text.trim() !== "")

    function choose() { folderDialog.open(); }

    function count(n) { return Number(n).toLocaleString(Qt.locale(), "f", 0); }

    onConfirmRequested: {
        importing = true;
        importError = "";
        const where = destination.currentIndex === 0 ? "favorites" : "album";
        controller.importFolder(folder, where, albumField.text.trim(), function (r) {
            root.importing = false;
            if (!r.ok) {
                root.importError = r.message || qsTr("The download could not be imported");
                return;
            }
            const done = r.imported + r.existing;
            let text = done === 1 ? qsTr("Imported 1 post") : qsTr("Imported %1 posts").arg(root.count(done));
            if (r.skipped > 0)
                text += qsTr(", %1 skipped").arg(root.count(r.skipped));
            Toasts.show(text);
            root.accept();
        });
    }

    SearchDownloadsController { id: controller }

    FolderDialog {
        id: folderDialog
        title: qsTr("Choose a Panbooru download folder")
        onAccepted: {
            const chosen = selectedFolder;
            controller.previewImport(chosen, function (r) {
                if (!r.ok) {
                    Toasts.show(r.error || qsTr("This folder is not a Panbooru download"), { tone: "info" });
                    return;
                }
                root.folder = chosen;
                root.info = r;
                root.importError = "";
                root.importing = false;
                destination.currentIndex = 1;
                albumField.text = r.name || "";
                root.open();
            });
        }
    }

    ColumnLayout {
        width: parent ? parent.width : 420
        spacing: 12

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 4
            Text {
                textFormat: Text.PlainText
                text: root.info.posts === 1 ? qsTr("1 post") : qsTr("%1 posts").arg(root.count(root.info.posts))
                color: Theme.text
                font.pixelSize: Theme.fontSize
                font.family: Theme.fontFamily
            }
            Text {
                textFormat: Text.PlainText
                visible: root.info.existing > 0
                text: qsTr("%1 already in your library").arg(root.count(root.info.existing))
                color: Theme.textDim
                font.pixelSize: Theme.fontSize
                font.family: Theme.fontFamily
            }
            Text {
                textFormat: Text.PlainText
                visible: root.info.missingFiles > 0
                text: root.info.missingFiles === 1 ? qsTr("1 file is missing and is skipped")
                      : qsTr("%1 files are missing and are skipped").arg(root.count(root.info.missingFiles))
                color: Theme.yellow
                font.pixelSize: Theme.fontSize
                font.family: Theme.fontFamily
            }
        }

        GridLayout {
            Layout.fillWidth: true
            columns: Shell.compact ? 1 : 2
            columnSpacing: 10
            rowSpacing: 10
            PbComboBox {
                id: destination
                Layout.fillWidth: Shell.compact
                model: [qsTr("Favorites"), qsTr("Album")]
                Accessible.name: qsTr("Import into")
            }
            PbTextField {
                id: albumField
                Layout.fillWidth: true
                visible: destination.currentIndex === 1
                placeholderText: qsTr("Album name")
                Accessible.name: qsTr("Album name")
            }
        }

        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            visible: root.importError !== ""
            text: root.importError
            wrapMode: Text.Wrap
            color: Theme.red
            font.pixelSize: Theme.fontSize
            font.family: Theme.fontFamily
        }
    }
}
