import QtQuick
import Panbooru

// Close-up sheet: the live count's states, right of the query and left of the filter buttons.
Rectangle {
    width: 1240; height: 484
    color: Theme.background
    readonly property var q: [
        { segs: [{ s: "kantoku", c: Theme.red }] },
        { segs: [{ s: "hatsune_miku", c: Theme.green }] },
        { segs: [{ s: "-", c: Theme.textFaint }, { s: "1boy", c: Theme.blue }] }
    ]
    Column {
        x: 26; y: 22; width: parent.width - 52
        spacing: 2
        Strip {
            title: "Applied"; note: "Total from the last search; Search idle."
            FieldBar { width: parent.width; anchors.verticalCenter: parent.verticalCenter; focused: false
                       tokens: q; count: "1,412" }
        }
        Strip {
            title: "Typing"; note: "Old number gives way to three faint dots after 450 ms of quiet."
            FieldBar { width: parent.width; anchors.verticalCenter: parent.verticalCenter; search: "pending"
                       tokens: q.concat([{ segs: [{ s: "smile", c: Theme.blue }], caret: true }]); countBusy: true }
        }
        Strip {
            title: "Draft count"; note: "What Search would return, incl. filters."
            FieldBar { width: parent.width; anchors.verticalCenter: parent.verticalCenter; search: "pending"
                       tokens: q.concat([{ segs: [{ s: "smile", c: Theme.blue }], caret: true }]); count: "618" }
        }
        Strip {
            title: "Large totals"; note: "Compact above one million."
            FieldBar { width: parent.width; anchors.verticalCenter: parent.verticalCenter; search: "pending"
                       tokens: [{ segs: [{ s: "1girl", c: Theme.blue }], caret: true }]; count: "6.2M" }
        }
        Strip {
            title: "Unavailable"; note: "Rate-limited, offline or no key: nothing shown."
            FieldBar { width: parent.width; anchors.verticalCenter: parent.verticalCenter; search: "pending"
                       tokens: q.concat([{ segs: [{ s: "smile", c: Theme.blue }], caret: true }]) }
        }
        Strip {
            title: "Empty query"; note: "No count; the gallery already shows everything."
            FieldBar { width: parent.width; anchors.verticalCenter: parent.verticalCenter; tokens: [] }
        }
    }
}
