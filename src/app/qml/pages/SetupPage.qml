import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Panbooru

// First run: claim the server with the bootstrap token (from the server's data dir) and a password.
Item {
    id: page
    property var params: ({})
    property string error: ""
    property bool busy: false

    function submit() {
        if (busy)
            return;
        busy = true;
        error = "";
        Api.callQuiet("POST", "/api/setup/owner", { token: token.text.trim(), password: password.text }, function (r) {
            busy = false;
            if (r.ok) {
                token.text = "";
                password.text = "";
                Router.reset("explore");
            } else if (r.status === 429) {
                error = qsTr("Too many attempts. Wait a moment, then try again.");
            } else {
                error = qsTr("Setup failed");
            }
        });
    }

    ColumnLayout {
        anchors.centerIn: parent
        width: 360
        spacing: 8

        Text {
            text: qsTr("Set up Panbooru")
            color: Theme.text
            font.pixelSize: 25
            font.weight: Font.Medium
            font.letterSpacing: -0.8
            Layout.bottomMargin: 14
        }
        Text { text: qsTr("Bootstrap token"); color: Theme.textMuted; font.pixelSize: 12 }
        PbTextField { id: token; Layout.fillWidth: true; focus: true; Accessible.name: qsTr("Bootstrap token") }
        Text { text: qsTr("Password"); color: Theme.textMuted; font.pixelSize: 12; Layout.topMargin: 4 }
        PbTextField {
            id: password
            Layout.fillWidth: true
            echoMode: TextInput.Password
            onAccepted: page.submit()
            Accessible.name: qsTr("Password")
        }
        PbButton {
            text: qsTr("Create owner")
            variant: "primary"
            Layout.fillWidth: true
            Layout.topMargin: 10
            enabled: !page.busy && token.text.length > 0 && password.text.length > 0
            onClicked: page.submit()
        }
        Text {
            visible: page.error.length > 0
            text: page.error
            color: Theme.red
            font.pixelSize: Theme.fontSize
            wrapMode: Text.Wrap
            Layout.fillWidth: true
            Accessible.role: Accessible.AlertMessage
            Accessible.name: text
        }
    }
}
