import QtQuick
import QtQuick.Layouts
import Panbooru

// Resolution, size, rating, score, posted date, the original-post link and, for a Multi-Booru tile,
// a link to each other booru's copy.
ViewerGlass {
    id: root

    property var post: null
    property real fileSize: -1
    signal openOriginalPost()
    /// `id`: the key of one of the post's other copies.
    signal openCopy(string id)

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

    /// The post's copies on other boorus, the acted one apart ([{id, booru}]).
    readonly property string actedId: post ? ViewerSupport.actId(post) : ""
    readonly property var otherCopies: post && post.copies ? post.copies.filter(c => c.id !== actedId) : []
    readonly property string originalName: post ? booruName(ViewerLogic.externalBooru(post)) : ""
    function booruName(booru) {
        BoorusController.boorus; // a renamed, added or removed booru
        return BoorusController.entry(booru).name || booru;
    }

    component PostLink: Text {
        id: link
        objectName: "postLink"
        signal activated()
        height: Math.max(implicitHeight, Theme.touchTarget)
        verticalAlignment: Text.AlignVCenter
        textFormat: Text.PlainText
        color: "#abbfdc"
        font.pixelSize: 12
        font.family: Theme.fontFamily
        font.underline: linkArea.containsMouse
        MouseArea {
            id: linkArea
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: link.activated()
        }
    }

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
                // Beside the taller link of the phone layout.
                Layout.alignment: Shell.compact ? Qt.AlignTop : Qt.AlignVCenter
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
            PostLink {
                text: root.originalName
                onActivated: root.openOriginalPost()
            }
            Repeater {
                model: root.otherCopies
                delegate: PostLink {
                    required property var modelData
                    text: root.booruName(modelData.booru)
                    onActivated: root.openCopy(modelData.id)
                }
            }
        }
    }
}
