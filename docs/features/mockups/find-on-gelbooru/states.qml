import QtQuick
import Panbooru

// Every other state of the lookup window.
Rectangle {
    width: 1360; height: grid.implicitHeight + 80
    color: Theme.background
    component Cell: Column {
        property string caption
        spacing: 10
        Text { text: parent.caption; color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily }
    }
    Grid {
        id: grid
        x: 40; y: 40; columns: 2; columnSpacing: 40; rowSpacing: 34
        Cell { caption: "First step"; LookupWindow { Note { busy: true; text: "Checking Gelbooru for this file" } } }
        Cell { caption: "Second step"; LookupWindow { Note { busy: true; text: "Asking SauceNAO" } } }
        Cell { caption: "Nothing found"; LookupWindow { footer: "60 SauceNAO searches left today"; Note { text: "No match found." } } }
        Cell { caption: "No key yet"; LookupWindow { action: "Open Settings"; Note { text: "This exact file isn't on Gelbooru."; detail: "To search by image, add a SauceNAO key." } } }
        Cell { caption: "Limit reached"; LookupWindow { Note { text: "SauceNAO's search limit is used up."; detail: "Try again tomorrow." } } }
        Cell { caption: "Key refused"; LookupWindow { action: "Open Settings"; Note { tone: Theme.red; text: "SauceNAO refused the key." } } }
        Cell { caption: "No connection"; LookupWindow { action: "Retry"; Note { tone: Theme.red; text: "SauceNAO can't be reached." } } }
        Cell { caption: "Video without an exact match"; LookupWindow { video: true; Note { text: "No match found."; detail: "Videos are only found when the exact file is on Gelbooru." } } }
        Cell { caption: "Not an image"; LookupWindow { unreadable: true; Note { tone: Theme.red; text: "This file can't be read as an image." } } }
    }
}
