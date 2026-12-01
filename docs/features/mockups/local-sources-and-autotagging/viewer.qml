import QtQuick
import Panbooru
import "../kit"

// A local file tagged on this Mac: provenance in the details card, suggested tags drawn faint
// with their confidence; hovering one offers keep / remove.
ViewerFrame {
    id: v
    hue: 0.74; seed: 31; aspect: 0.71
    panelWidth: 318
    panel: Item {
        anchors.fill: parent
        Column {
            x: 0; y: 64
            width: 310
            spacing: 8
            ProvenanceCard {
                width: parent.width
                provenance: "Tagged on this Mac"
                provenanceDetail: "No match on Gelbooru or SauceNAO"
                actionText: "Look up again"
                fields: [
                    { k: "Resolution", v: "1200 × 1700" },
                    { k: "File size", v: "1.8 MB" },
                    { k: "Rating", v: "General" },
                    { k: "Added", v: "1 Dec 2026" },
                    { k: "File", v: "IMG_0412.png", link: true }
                ]
            }
            MachineTags {
                width: parent.width
                groups: [
                    { label: "Character", category: "character", tags: [
                        { display: "original character", machine: true, conf: 0.91 } ] },
                    { label: "General", category: "general", tags: [
                        { display: "1girl", machine: false, count: "" },
                        { display: "cloud", machine: true, conf: 0.52 },
                        { display: "long hair", machine: true, conf: 0.88, hover: true },
                        { display: "outdoors", machine: true, conf: 0.71 },
                        { display: "sky", machine: true, conf: 0.77 },
                        { display: "smile", machine: true, conf: 0.64 },
                        { display: "solo", machine: false, count: "" },
                        { display: "sundress", machine: true, conf: 0.41 },
                        { display: "white dress", machine: true, conf: 0.83 } ] }
                ]
            }
        }
    }
}
