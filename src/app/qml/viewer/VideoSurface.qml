import QtQuick
import QtMultimedia
import Panbooru

// Plays one video post: the stored original, or the remote file streamed while it downloads into the cache. Autoplays on first open (paused at the
// remembered position on a revisit), loops, and remembers volume/mute in MediaLogic.
Item {
    id: root

    required property var post
    required property string mediaBase
    property string posterUrl: ""
    /// Loads but does not start playing (a blurred blacklisted post); playback starts as usual
    /// once it turns false.
    property bool holdPlayback: false
    property bool _held: false
    /// Clicks toggle playback after the double-click interval; double-click asks for fullscreen.
    signal fullscreenToggle()
    signal interacted()

    readonly property alias player: player
    readonly property bool ready: player.mediaStatus === MediaPlayer.LoadedMedia
        || player.mediaStatus === MediaPlayer.BufferedMedia
        || player.mediaStatus === MediaPlayer.EndOfMedia
    /// The whole file is on disk (read from the library, or its download finished); playback may
    /// start earlier, from a stream of the download.
    readonly property bool resolved: _onDisk
    property bool _onDisk: false
    readonly property bool failed: player.error !== MediaPlayer.NoError || _resolveFailed
    readonly property bool playing: player.playbackState === MediaPlayer.PlayingState
    property real volume: 1
    property bool muted: false
    property bool _started: false
    property bool _resolveFailed: false

    function togglePlayback() {
        if (player.playbackState === MediaPlayer.PlayingState)
            player.pause();
        else
            player.play();
    }
    function seekBy(seconds) {
        const dur = player.duration > 0 ? player.duration : 0;
        player.position = Math.max(0, Math.min(dur, player.position + seconds * 1000));
    }
    function setVolume(value) {
        volume = Math.max(0, Math.min(1, value));
        muted = volume === 0;
        MediaLogic.writePlaybackPreference(volume, muted);
    }
    function toggleMute() {
        muted = !muted;
        MediaLogic.writePlaybackPreference(volume, muted);
    }
    function remember() {
        if (root.post && player.position > 0)
            MediaLogic.savePosition(root.post.id, player.position / 1000);
    }

    // The surface lives as long as the stage, which hands it a new post (often right after
    // creation), so the file is resolved again whenever the media changes.
    property string _loadedBase: ""
    function _load() {
        const base = root.mediaBase;
        if (base === _loadedBase)
            return;
        _loadedBase = base;
        player.stop();
        player.source = "";
        _started = false;
        _held = false;
        _resolveFailed = false;
        _onDisk = false;
        if (!base)
            return;
        Api.resolveStream(base, function (url) {
            if (root.mediaBase !== base)
                return;
            if (url)
                player.source = url;
            else
                root._resolveFailed = true;
        });
        // Joins the same download; answers once the file is complete on disk.
        Api.resolveFile(base, function (url) {
            if (root.mediaBase === base && url)
                root._onDisk = true;
        });
    }
    onMediaBaseChanged: _load()
    onHoldPlaybackChanged: {
        if (holdPlayback && playing) {
            player.pause();
            _held = true;
        } else if (!holdPlayback && _held) {
            _held = false;
            _startPlayback();
        }
    }

    Component.onCompleted: {
        const pref = MediaLogic.readPlaybackPreference();
        volume = pref.volume;
        muted = pref.muted;
        _load();
    }
    Component.onDestruction: {
        remember();
        player.stop();
    }

    Image {
        anchors.fill: parent
        visible: !root.ready || !video.visible
        source: root.posterUrl
        fillMode: Image.PreserveAspectFit
        asynchronous: true
    }

    MediaPlayer {
        id: player
        videoOutput: video
        audioOutput: AudioOutput {
            volume: root.volume
            muted: root.muted
        }
        loops: MediaPlayer.Infinite
        onMediaStatusChanged: {
            const st = player.mediaStatus;
            if (root._started || !(st === MediaPlayer.LoadedMedia || st === MediaPlayer.BufferedMedia))
                return;
            root._started = true;
            if (root.holdPlayback) {
                root._held = true;
                player.pause();
                return;
            }
            root._startPlayback();
        }
    }
    function _startPlayback() {
        const saved = MediaLogic.savedPosition(root.post.id);
        if (saved !== null && saved !== undefined && saved > 0) {
            player.position = saved * 1000;
            player.pause();
        } else {
            player.play();
        }
    }

    VideoOutput {
        id: video
        anchors.fill: parent
        fillMode: VideoOutput.PreserveAspectFit
    }

    Timer {
        id: clickTimer
        interval: 250
        onTriggered: {
            root.togglePlayback();
            root.interacted();
        }
    }
    TapHandler {
        enabled: !root.holdPlayback
        onTapped: (point, button) => {
            if (tapCount === 1)
                clickTimer.restart();
        }
        onDoubleTapped: {
            clickTimer.stop();
            root.fullscreenToggle();
        }
    }
}
