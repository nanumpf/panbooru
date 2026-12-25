import QtQuick
import QtQuick.Layouts
import Panbooru

// One task in the popover. percent: 0..100 determinate, -1 indeterminate, -2 no meter (failed
// cards never show one: their text says how far the task got).
//
// Live numbers never move the layout: every figure uses tabular digits, the state text sits in a
// right-aligned slot as wide as "100%", and `detail` / `detailEnd` share one line that elides
// instead of wrapping. Text that wraps (`note`, `error`) must not change while the task runs.
//
// `actions` are the buttons under the text ({id, label, quiet}); `closeAction` ({id, label}:
// Cancel or Dismiss) is the small x in the title row, so a list of tasks is not a wall of
// buttons. `posts` ({itemId, postId, blacklisted}) shows thumbnails, blurred as album covers are;
// one with a postId opens it.
Rectangle {
    id: root
    property string icon
    property string title
    property string stateText
    property string tone: "running"     // running | paused | failed | done
    property real percent: -2
    property string detail              // live, one line, left
    property string detailEnd           // live, one line, right (e.g. bytes so far)
    property string note                // static, wraps
    property string error
    property string errorTail
    property var actions: []
    property var closeAction: null
    property var posts: []
    property int morePosts: 0
    property var brokenThumbs: ({})     // itemId -> true: not requested again
    signal action(string id)
    signal thumbFailed(string itemId)
    signal openPost(string postId)

    readonly property color toneColor: tone === "failed" ? Theme.red
                                       : tone === "done" ? Theme.green
                                       : tone === "paused" ? Theme.yellow : Theme.textMuted
    readonly property var tabular: ({ "tnum": 1 })

    implicitHeight: col.implicitHeight + 20
    radius: 9
    color: tone === "failed" ? Theme.taskFailedBg : Theme.taskCardBg
    border.width: tone === "failed" ? 1 : 0
    border.color: Theme.taskFailedBorder

    Accessible.role: Accessible.Grouping
    Accessible.name: [title, stateText, error !== "" ? error : detail].filter(s => s !== "").join(", ")

    TextMetrics {
        id: slot
        font.pixelSize: 11
        font.features: root.tabular
        text: "100%"
    }

    ColumnLayout {
        id: col
        anchors.fill: parent
        anchors.margins: 10
        // The x sits in the corner: less inset on the right so it lines up with the padding.
        anchors.rightMargin: root.closeAction ? 6 : 10
        anchors.topMargin: root.closeAction ? 7 : 10
        spacing: 6

        RowLayout {
            Layout.fillWidth: true
            visible: root.title !== ""
            spacing: 7
            Icon {
                visible: root.icon !== ""
                name: root.icon
                size: 13
                color: root.tone === "failed" ? Theme.red : root.tone === "done" ? Theme.green : Theme.taskIcon
                Layout.alignment: Qt.AlignVCenter
            }
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: root.title
                color: Theme.taskTitle
                font.pixelSize: 12
                font.weight: Font.Medium
                font.features: root.tabular
                elide: Text.ElideRight
            }
            Text {
                textFormat: Text.PlainText
                Layout.minimumWidth: Math.ceil(slot.advanceWidth)
                horizontalAlignment: Text.AlignRight
                text: root.stateText
                color: root.toneColor
                font.pixelSize: 11
                font.features: root.tabular
            }
            IconButton {
                visible: !!root.closeAction
                iconName: "x"
                label: root.closeAction ? root.closeAction.label : ""
                iconSize: 12
                iconColor: hovered ? Theme.text : Theme.textMuted
                implicitWidth: Math.max(22, Theme.touchTarget)
                implicitHeight: Math.max(22, Theme.touchTarget)
                Layout.leftMargin: -3
                onClicked: root.action(root.closeAction.id)
            }
        }
        TaskMeter {
            Layout.fillWidth: true
            Layout.topMargin: 1
            Layout.bottomMargin: 1
            Layout.rightMargin: root.closeAction ? 4 : 0
            visible: root.percent > -2 && root.tone !== "failed"
            tone: root.tone
            percent: root.percent
            indeterminate: root.percent < 0 && root.tone === "running"
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.rightMargin: root.closeAction ? 4 : 0
            visible: root.error === "" && (root.detail !== "" || root.detailEnd !== "")
            spacing: 8
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: root.detail
                color: Theme.textMuted
                font.pixelSize: 11
                font.features: root.tabular
                elide: Text.ElideRight
            }
            Text {
                textFormat: Text.PlainText
                visible: root.detailEnd !== ""
                text: root.detailEnd
                color: Theme.textMuted
                font.pixelSize: 11
                font.features: root.tabular
            }
        }
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            Layout.rightMargin: root.closeAction ? 4 : 0
            visible: root.error === "" && root.note !== ""
            text: root.note
            color: Theme.textMuted
            font.pixelSize: 11
            wrapMode: Text.Wrap
        }
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            Layout.rightMargin: root.closeAction ? 4 : 0
            visible: root.error !== ""
            text: root.error + (root.errorTail !== "" ? "\n" + root.errorTail : "")
            color: Theme.red
            font.pixelSize: 11
            font.features: root.tabular
            wrapMode: Text.Wrap
            lineHeight: 1.1
        }
        Flow {
            Layout.fillWidth: true
            visible: root.posts.length > 0
            spacing: 4
            Repeater {
                model: root.posts
                delegate: Item {
                    id: thumb
                    required property var modelData
                    readonly property bool opens: !!modelData.postId
                    readonly property bool blurred: CollectionData.faceBlurred(modelData)
                    readonly property string source:
                        modelData.itemId && !root.brokenThumbs[modelData.itemId]
                        ? Api.image("/api/library/originals/" + Api.encode(modelData.itemId) + "?recipe=thumb")
                        : ""
                    readonly property real shownOpacity: thumbHover.hovered && opens ? 0.8 : 1
                    width: 36
                    height: 36
                    activeFocusOnTab: opens
                    Accessible.role: opens ? Accessible.Button : Accessible.Graphic
                    Accessible.name: opens ? qsTr("Open post %1").arg(modelData.postId) : qsTr("Post")
                    Accessible.onPressAction: if (opens) root.openPost(modelData.postId)
                    Keys.onReturnPressed: if (opens) root.openPost(modelData.postId)
                    Keys.onSpacePressed: if (opens) root.openPost(modelData.postId)

                    SquircleImage {
                        objectName: "sharpThumb"
                        anchors.fill: parent
                        visible: !thumb.blurred
                        radius: 7
                        source: thumb.blurred ? "" : thumb.source
                        sourceSize: Qt.size(72, 72)
                        opacity: thumb.shownOpacity
                        onStatusChanged: if (status === Image.Error) root.thumbFailed(thumb.modelData.itemId)
                    }
                    Loader {
                        anchors.fill: parent
                        active: thumb.blurred
                        opacity: thumb.shownOpacity
                        sourceComponent: BlurredCover {
                            objectName: "blurredThumb"
                            radius: 7
                            source: thumb.source
                            onStatusChanged: if (status === Image.Error) root.thumbFailed(thumb.modelData.itemId)
                        }
                    }
                    FocusRing { shown: thumb.activeFocus; baseRadius: 7 }
                    HoverHandler { id: thumbHover; cursorShape: thumb.opens ? Qt.PointingHandCursor : Qt.ArrowCursor }
                    TapHandler { enabled: thumb.opens; onTapped: root.openPost(thumb.modelData.postId) }
                    PbToolTip { text: qsTr("Open post %1").arg(thumb.modelData.postId); visible: thumb.opens && thumbHover.hovered }
                }
            }
            Text {
                textFormat: Text.PlainText
                visible: root.morePosts > 0
                height: 36
                verticalAlignment: Text.AlignVCenter
                leftPadding: 4
                text: qsTr("+%1").arg(root.morePosts)
                color: Theme.textMuted
                font.pixelSize: 11
                font.features: root.tabular
            }
        }
        RowLayout {
            visible: root.actions.length > 0
            Layout.topMargin: 2
            spacing: 4
            Repeater {
                model: root.actions
                delegate: TaskButton {
                    required property var modelData
                    text: modelData.label
                    quiet: modelData.quiet === true
                    onClicked: root.action(modelData.id)
                }
            }
        }
    }
}
