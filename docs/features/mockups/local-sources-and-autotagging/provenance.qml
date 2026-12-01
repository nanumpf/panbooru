import QtQuick
import Panbooru

// Close-up: the provenance line of the details card in its four states.
Rectangle {
    width: 1336; height: 228
    color: "#14121c"
    Row {
        x: 24; y: 24
        spacing: 16
        ProvenanceCard {
            width: 310
            provenanceIcon: "check"; provenanceColor: Theme.green
            provenance: "Matched on Gelbooru"
            provenanceDetail: "Same file · #9,733,021"
            fields: [ { k: "Resolution", v: "2480 × 3508" }, { k: "Score", v: "57" },
                      { k: "Original post", v: "Gelbooru", link: true }, { k: "File", v: "IMG_0398.png", link: true } ]
        }
        ProvenanceCard {
            width: 310
            provenanceIcon: "check"; provenanceColor: Theme.green
            provenance: "Matched on Gelbooru · 94%"
            provenanceDetail: "Found by SauceNAO · #9,812,345"
            actionText: "Unlink"
            fields: [ { k: "Resolution", v: "1200 × 1700" }, { k: "Score", v: "41" },
                      { k: "Original post", v: "Gelbooru", link: true }, { k: "File", v: "IMG_0412.png", link: true } ]
        }
        ProvenanceCard {
            width: 310
            provenance: "Tagged on this Mac"
            provenanceDetail: "SauceNAO lookup queued"
            fields: [ { k: "Resolution", v: "900 × 1400" }, { k: "Rating", v: "General" },
                      { k: "Added", v: "1 Dec 2026" }, { k: "File", v: "IMG_0533.jpg", link: true } ]
        }
        ProvenanceCard {
            width: 310
            provenanceIcon: "alert"; provenanceColor: Theme.yellow
            provenance: "Possible match · 72%"
            provenanceDetail: "Tagged on this Mac until reviewed"
            actionText: "Review"
            fields: [ { k: "Resolution", v: "1200 × 1700" }, { k: "Rating", v: "General" },
                      { k: "Added", v: "1 Dec 2026" }, { k: "File", v: "IMG_0415.png", link: true } ]
        }
    }
}
