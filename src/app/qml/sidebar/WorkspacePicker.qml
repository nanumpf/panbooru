import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Panbooru

// Workspace picker (WorkspacePicker.svelte): modal while `Workspace.phase === "picker"`. It stays
// until a workspace is opened; Escape does not dismiss it.
Popup {
    id: root

    property double now: Date.now()
    property var pending: null     // {kind: "takeover"|"delete", workspace}

    parent: Overlay.overlay
    anchors.centerIn: Overlay.overlay
    modal: true
    focus: true
    closePolicy: Popup.NoAutoClose
    padding: 26
    width: Math.min(520, (parent ? parent.width : 520) - 40)
    visible: Workspace.phase === "picker"
    Overlay.modal: Rectangle { color: Theme.scrim }

    background: PopupSurface {
        radius: Theme.radiusDialog
        color: Theme.dialogBg
        border.color: Theme.dialogBorder
        shadowStrength: 0.6
    }

    onVisibleChanged: if (visible) { now = Date.now(); Workspace.refreshWorkspaces(); }

    Timer { interval: 30000; repeat: true; running: root.visible; onTriggered: root.now = Date.now() }
    Timer {
        interval: 4000; repeat: true; running: root.visible
        onTriggered: if (!Workspace.busy) Workspace.refreshWorkspaces()
    }

    function lastUsed(at) {
        const seconds = Math.max(0, Math.round((now - at) / 1000));
        if (seconds < 60) return qsTr("just now");
        const minutes = Math.round(seconds / 60);
        if (minutes < 60) return qsTr("%1 min ago").arg(minutes);
        const hours = Math.round(minutes / 60);
        if (hours < 24) return qsTr("%1 h ago").arg(hours);
        const days = Math.round(hours / 24);
        if (days < 30) return qsTr("%1 d ago").arg(days);
        return new Date(at).toLocaleDateString();
    }

    contentItem: FocusScope {
        implicitHeight: col.implicitHeight
        ColumnLayout {
            id: col
            anchors.fill: parent
            spacing: 10

            Text {
                text: qsTr("Choose a workspace")
                color: "#e4e8f0"
                font.pixelSize: 19
                font.weight: Font.Medium
            }
            Text {
                Layout.fillWidth: true
                visible: Workspace.pickerNotice !== ""
                text: Workspace.pickerNotice
                color: Theme.yellow
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSize
                Accessible.role: Accessible.AlertMessage
            }
            Text {
                Layout.fillWidth: true
                visible: Workspace.error !== ""
                text: Workspace.error
                color: Theme.red
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSize
                Accessible.role: Accessible.AlertMessage
            }
            Text {
                visible: Workspace.workspaces.length === 0
                text: qsTr("No workspaces yet. Create one to start exploring.")
                color: Theme.textMuted
                font.pixelSize: Theme.fontSize
            }

            ListView {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(contentHeight, 320)
                visible: Workspace.workspaces.length > 0
                clip: true
                spacing: 6
                model: Workspace.workspaces
                delegate: Rectangle {
                    id: row
                    required property var modelData
                    width: ListView.view.width
                    height: 56
                    radius: 10
                    color: "#08ffffff"
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 14
                        anchors.rightMargin: 10
                        spacing: 6
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                Layout.fillWidth: true
                                text: row.modelData.name
                                color: Theme.text
                                font.pixelSize: 14
                                elide: Text.ElideRight
                            }
                            Text {
                                text: qsTr("Last used %1").arg(root.lastUsed(row.modelData.lastAccessedAt))
                                      + (row.modelData.heldByOther ? "  ·  " + qsTr("Open elsewhere") : "")
                                color: Theme.textMuted
                                font.pixelSize: 11
                            }
                        }
                        PbButton {
                            text: row.modelData.heldByOther ? qsTr("Take over") : qsTr("Open")
                            variant: row.modelData.heldByOther ? "plain" : "primary"
                            enabled: !Workspace.busy
                            implicitHeight: 30
                            onClicked: row.modelData.heldByOther
                                       ? (root.pending = { kind: "takeover", workspace: row.modelData }, confirm.open())
                                       : Workspace.openWorkspace(row.modelData.id)
                        }
                        PbButton {
                            text: qsTr("Rename")
                            variant: "quiet"
                            implicitHeight: 30
                            onClicked: { root.pending = { workspace: row.modelData }; prompt.ask(qsTr("Rename workspace"), row.modelData.name); }
                        }
                        PbButton {
                            text: qsTr("Delete")
                            variant: "quiet"
                            implicitHeight: 30
                            onClicked: { root.pending = { kind: "delete", workspace: row.modelData }; confirm.open(); }
                        }
                    }
                }
            }

            RowLayout {
                Layout.topMargin: 8
                Item { Layout.fillWidth: true }
                PbButton {
                    text: qsTr("New workspace")
                    variant: "primary"
                    enabled: !Workspace.busy
                    onClicked: { root.pending = { kind: "create" }; prompt.ask(qsTr("New workspace"), Workspace.defaultWorkspaceName()); }
                }
            }
        }
    }

    TextPromptDialog {
        id: prompt
        onSubmitted: name => {
            const p = root.pending;
            if (!p) return;
            if (p.kind === "create") Workspace.createWorkspace(name);
            else Workspace.renameWorkspace(p.workspace.id, name);
        }
    }

    PbDialog {
        id: confirm
        readonly property bool isDelete: root.pending && root.pending.kind === "delete"
        title: !root.pending || !root.pending.workspace ? "" : isDelete
               ? qsTr("Delete “%1”?").arg(root.pending.workspace.name)
               : qsTr("Take over “%1”?").arg(root.pending.workspace.name)
        confirmText: isDelete ? qsTr("Delete") : qsTr("Take over")
        danger: isDelete
        onAccepted: {
            const p = root.pending;
            if (!p) return;
            if (p.kind === "delete") Workspace.deleteWorkspace(p.workspace.id);
            else Workspace.openWorkspace(p.workspace.id, true);
        }
        Text {
            width: parent.width
            text: confirm.isDelete ? qsTr("Its open views and closed history are removed. Your library is not affected.")
                                    : qsTr("It is open in another window or device. Taking it over closes it there.")
            color: "#929daf"
            wrapMode: Text.Wrap
            font.pixelSize: Theme.fontSize
        }
    }
}
