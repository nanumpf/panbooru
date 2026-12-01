import QtQuick
import Panbooru
import "../kit"

// A saved post that Gelbooru no longer has: the local original still shows; the details panel
// says so in the "Original post" field, and the metadata line says when it was last seen.
ViewerFrame {
    id: frame
    hue: 0.86; seed: 47; aspect: 1.42
    panelWidth: 330
    panel: Column {
        x: 0; y: 64
        width: frame.panelWidth - 8
        spacing: 8
        DetailsCard {
            width: parent.width
            deleted: true
            checked: "Last seen on Gelbooru 12 Oct 2026"
            fields: [
                { k: "Resolution", v: "3840 × 2160" },
                { k: "File size", v: "6.8 MB" },
                { k: "Rating", v: "General" },
                { k: "Score", v: "64" },
                { k: "Posted", v: "02/08/2023" }
            ]
        }
        TagPanel {
            width: parent.width
            groups: [
                { label: "Artist", category: "artist", tags: [ { name: "artist_name", display: "artist name", count: null } ] },
                { label: "Metadata", category: "metadata", tags: [ { name: "absurdres", display: "absurdres", count: 1840221 } ] },
                { label: "General", category: "general", tags: [
                    { name: "city", display: "city", count: 98330 },
                    { name: "night", display: "night", count: 512448 },
                    { name: "no_humans", display: "no humans", count: 702118 },
                    { name: "scenery", display: "scenery", count: 210448 },
                    { name: "sky", display: "sky", count: 1702553 } ] }
            ]
        }
    }
}
