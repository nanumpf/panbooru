import QtQuick
import QtQuick.Layouts
import Panbooru

// Resolution, size, rating, score, posted date and the original-post link.
ViewerGlass {
    id: root

    property var post: null
    property real fileSize: -1
    signal openOriginalPost()

    radius: 14
    implicitHeight: grid.implicitHeight + 36

    readonly property var ratingLabels: ({
        g: qsTr("General"), s: qsTr("Sensitive"), q: qsTr("Questionable"), e: qsTr("Explicit"),
        general: qsTr("General"), sensitive: qsTr("Sensitive"),
        questionable: qsTr("Questionable"), explicit: qsTr("Explicit")
    })

    function bytes(n) {
        if (!(n >= 0)) return "—";
        if (n < 1024) return Math.round(n) + " B";
        if (n < 1024 * 1024) return (n / 1024).toFixed(1) + " KB";
        if (n < 1024 * 1024 * 1024) return (n / 1024 / 1024).toFixed(1) + " MB";
        return (n / 1024 / 1024 / 1024).toFixed(1) + " GB";
    }
    function dateText(ms) {
        return typeof ms === "number" && isFinite(ms)
            ? new Date(ms).toLocaleDateString(Qt.locale(), Locale.ShortFormat) : "—";
    }
    readonly property string sizeText: bytes(post && typeof post.fileSize === "number" ? post.fileSize : fileSize)
    readonly property var fields: !post ? [] : [
        { k: qsTr("Resolution"), v: post.width + " × " + post.height },
        { k: qsTr("File size"), v: sizeText },
        { k: qsTr("Rating"), v: post.rating ? (ratingLabels[String(post.rating).toLowerCase()] || post.rating) : "—" },
        { k: qsTr("Score"), v: typeof post.score === "number" ? String(post.score) : "—" },
        { k: qsTr("Posted"), v: dateText(post.postedAt) }
    ]

    GridLayout {
        id: grid
        x: 18; y: 18
        width: parent.width - 36
        columns: 2
        columnSpacing: 12
        rowSpacing: 15
        Repeater {
            model: root.fields
            delegate: Column {
                required property var modelData
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                spacing: 3
                Text { textFormat: Text.PlainText; text: modelData.k; color: "#87909d"; font.pixelSize: 10; font.family: Theme.fontFamily }
                Text { textFormat: Text.PlainText; text: modelData.v; color: Theme.text; font.pixelSize: 12; font.family: Theme.fontFamily }
            }
        }
        Column {
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            spacing: 3
            Text { text: qsTr("Original post"); color: "#87909d"; font.pixelSize: 10; font.family: Theme.fontFamily }
            Text {
                text: "Gelbooru"
                color: "#abbfdc"
                font.pixelSize: 12
                font.family: Theme.fontFamily
                font.underline: linkArea.containsMouse
                MouseArea {
                    id: linkArea
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.openOriginalPost()
                }
            }
        }
    }
}
