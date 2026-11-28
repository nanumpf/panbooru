import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Panbooru

// Sign in with the owner password. Also lets the user change the server URL.
Item {
    id: page
    property var params: ({})
    property string error: ""
    property bool busy: false

    function submit() {
        if (busy || password.text.length === 0)
            return;
        busy = true;
        error = "";
        Api.callQuiet("POST", "/api/auth/login", { password: password.text }, function (r) {
            busy = false;
            password.text = "";
            if (r.ok)
                Router.reset("explore");
            else if (r.status === 429)
                error = qsTr("Too many attempts. Wait a moment, then try again.");
            else if (r.status === 0)
                error = qsTr("Cannot reach the server.");
            else
                error = qsTr("Login failed");
        });
    }

    ColumnLayout {
        anchors.centerIn: parent
        width: 320
        spacing: 8

        Text {
            text: qsTr("Panbooru")
            color: Theme.text
            font.pixelSize: 25
            font.weight: Font.Medium
            font.letterSpacing: -0.8
            Layout.bottomMargin: 14
        }
        Text { text: qsTr("Server"); color: Theme.textMuted; font.pixelSize: 12 }
        PbTextField {
            id: server
            Layout.fillWidth: true
            text: Api.serverUrl
            onEditingFinished: if (text !== Api.serverUrl) Api.serverUrl = text
            Accessible.name: qsTr("Server URL")
        }
        Text { text: qsTr("Password"); color: Theme.textMuted; font.pixelSize: 12; Layout.topMargin: 4 }
        PbTextField {
            id: password
            Layout.fillWidth: true
            echoMode: TextInput.Password
            focus: true
            onAccepted: page.submit()
            Accessible.name: qsTr("Password")
        }
        PbButton {
            text: qsTr("Sign in")
            variant: "primary"
            enabled: !page.busy && password.text.length > 0
            Layout.fillWidth: true
            Layout.topMargin: 10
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
