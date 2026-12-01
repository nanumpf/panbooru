import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// Close-up: the existing task popover (real TaskList) gains one footer link, "All tasks", that
// opens the Tasks page. Failures still show here first; the page holds the full list and history.
Rectangle {
    width: 520; height: 760
    color: Theme.background
    SideBar {
        height: parent.height
        views: [ { label: "kantoku", icon: "artist", color: Theme.red } ]
        albums: [ { label: "Wallpapers", hue: 0.58 } ]
        footer: TaskBar {
            width: parent.width
            t: ({ percent: 38, caption: "3 tasks running · 1 failed" })
            tone: "failed"
        }
    }
    PopupSurface {
        x: 10; y: 760 - 58 - height
        width: 340
        height: pcol.implicitHeight + 12
        ColumnLayout {
            id: pcol
            x: 6; y: 6; width: parent.width - 12
            spacing: 4
            TaskList {
                Layout.fillWidth: true
                t: ({
                    imports: [ { id: "a", title: "Add to Wallpapers", stateText: "62%", tone: "running", percent: 62, state: "leased",
                                 detail: "1,240 of 2,000 checked · 318 posts added" },
                               { id: "m", title: "Refresh metadata · Library", stateText: "13%", tone: "running", percent: 13, state: "leased",
                                 detail: "1,312 of 9,842 checked · 41 updated" } ],
                    pausable: true,
                    downloads: { count: 14, percent: 41, sizes: "86.2 MB of 210 MB", rate: "4.8 MB/s", jobId: "j" },
                    failedJobs: [ { id: "f1", error: "Gelbooru no longer has this file." } ],
                    failedJobCount: 1
                })
            }
            Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; Layout.topMargin: 2; color: "#2a303b" }
            RowLayout {
                Layout.fillWidth: true; Layout.preferredHeight: 30
                Text { Layout.leftMargin: 6; Layout.fillWidth: true; text: "All tasks"; color: "#abbfdc"; font.pixelSize: 12 }
            }
        }
    }
}
