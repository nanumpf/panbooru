import QtQuick
import Panbooru

// The tile menu of a post from another booru.
Page {
    id: page
    seed: 23
    ContextMenu { id: menu }
    Item { id: anchor; x: 470; y: 330; width: 1; height: 1 }
    Timer {
        interval: 150; running: true
        onTriggered: {
            menu.show(anchor, 0, 0, [
                { id: "album", label: "Add to album", icon: "book-image" },
                { id: "favorite", label: "Favorite", icon: "heart" },
                { id: "download", label: "Download", icon: "download" },
                { id: "source", label: "Open booru page", icon: "external" },
                { id: "copy-link", label: "Copy booru link", icon: "link" },
                { id: "find", label: "Find on Gelbooru", icon: "search" }
            ]);
            menu.currentIndex = 5;
        }
    }
}
