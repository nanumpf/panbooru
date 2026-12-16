import QtQuick
import Panbooru

// Name prompt for rename / create. Empty or whitespace-only names are rejected with a small
// inline message and the dialog stays open. `accepted(text)` carries the trimmed name.
//   prompt.ask("Rename album", album.name)   // sets title and initial text, then opens
PbDialog {
    id: root

    property string text: ""
    property string placeholder: ""
    property string emptyMessage: qsTr("Enter a name.")
    property bool showError: false
    signal submitted(string text)

    initialFocus: field
    confirmText: qsTr("Save")

    function ask(dialogTitle, initial) {
        title = dialogTitle;
        text = initial || "";
        showError = false;
        open();
    }

    onOpened: { field.text = root.text; field.selectAll(); }

    function submit() {
        const t = field.text.trim();
        if (t.length === 0) {
            showError = true;
            return;
        }
        text = t;
        accept();
    }

    manualConfirm: true
    onConfirmRequested: submit()

    onAccepted: submitted(text)

    Column {
        width: parent.width
        spacing: 6
        PbTextField {
            id: field
            width: parent.width
            placeholderText: root.placeholder
            error: root.showError
            Accessible.name: root.title
            onTextChanged: if (root.showError && text.trim().length > 0) root.showError = false
            onAccepted: root.submit()
        }
        Text {
            textFormat: Text.PlainText
            visible: root.showError
            text: root.emptyMessage
            color: Theme.red
            font.pixelSize: 12
            font.family: Theme.fontFamily
            Accessible.role: Accessible.AlertMessage
        }
    }
}
