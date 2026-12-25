import QtQuick
import QtMultimedia
import Panbooru

// Plays one video post: the stored original, or the remote file streamed while it downloads into
// the cache. Autoplays on first open (paused at the remembered position on a revisit), loops, and
// remembers volume/mute in MediaLogic. ViewerSlideshow plays it once from the start instead.
Item {
    id: root

    required property var post
    required property string mediaBase
    property string posterUrl: ""
    /// Loads but does not start playing (a blurred blacklisted post); playback starts as usual
    /// once it turns false.
    property bool holdPlayback: false
    property bool _held: false
    /// In a slideshow: opens at the start, playing, and remembers no position.
    property bool slideshow: false
    /// Starts over at its end; otherwise `ended` follows.
    property bool loop: true
    /// Without sound, whatever is remembered.
    property bool forceMuted: false
    /// Called for Play and Pause instead, when set.
    property var playbackToggle: null
    signal ended()
    /// Clicks toggle playback after the double-click interval; double-click asks for fullscreen.
    signal fullscreenToggle()
    signal interacted()

    readonly property alias player: player
    readonly property bool ready: player.ready
    /// Nothing moves although it should: the first bytes or the place skipped to are on their way.
    readonly property bool waiting: !failed && (!player.ready || player.stalled)
    /// The whole file is on disk (read from the library, or its download finished); playback may
    /// start earlier, from a stream of the download.
    readonly property bool resolved: _onDisk
    property bool _onDisk: false
    /// What already arrived keeps playing after a failed download, until it runs out.
    readonly property bool failed: player.failed || (_loadFailed && (!player.ready || player.stalled))
    readonly property bool playing: player.playing
    property real volume: 1
    property bool muted: false
    property bool _loadFailed: false
    property real _stream: 0

    function togglePlayback() {
        if (playbackToggle) {
            playbackToggle();
            return;
        }
        if (player.playing)
            player.pause();
        else
            player.play();
    }
    /// From the start, again.
    function replay() {
        if (failed)
            _open(0, true);
        else if (holdPlayback)
            player.seek(0);
        else
            player.replay();
    }
    /// What `holdPlayback` has paused stays paused when it ends.
    function forgetHold() {
        _held = false;
    }
    function seekBy(seconds) {
        player.seek(player.position + seconds * 1000);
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
        if (root.post && !slideshow && player.position > 0)
            MediaLogic.savePosition(root.post.id, player.position / 1000);
    }

    // The surface lives as long as the stage, which hands it a new post (often right after
    // creation), so the file is opened again whenever the media changes.
    property string _loadedBase: ""
    function _load() {
        const base = root.mediaBase;
        if (base === _loadedBase)
            return;
        _loadedBase = base;
        _close();
        // Later: `post` may still be the previous one here, and stepping quickly through posts
        // opens nothing.
        Qt.callLater(root._openPost);
    }
    function _openPost() {
        if (!_loadedBase)
            return;
        const saved = slideshow ? 0 : MediaLogic.savedPosition(root.post.id);
        const at = saved > 0 ? saved * 1000 : 0;
        _open(at, at === 0); // paused where it was left
    }
    function _close() {
        if (_stream)
            Api.closeStream(_stream); // stops the download of a video nobody watches
        _stream = 0;
        player.unload();
        _loadFailed = false;
        _onDisk = false;
        _held = false;
    }
    function _open(at, play) {
        _close();
        const base = _loadedBase;
        _stream = Api.openStream(base, function (url) {
            if (root._loadedBase !== base)
                return;
            if (!url) {
                root._loadFailed = true;
                return;
            }
            const plays = play || root.slideshow; // started while it was still loading, paused
            root._held = plays && root.holdPlayback;
            player.load(url, at, plays && !root.holdPlayback);
        }, function (ok) {
            if (root._loadedBase !== base)
                return;
            root._stream = 0;
            root._onDisk = ok;
            if (!ok)
                root._loadFailed = true;
        });
    }
    /// After a failure: the same place again, with what was downloaded so far.
    function retry() {
        _open(player.position, true);
    }
    onMediaBaseChanged: _load()
    onHoldPlaybackChanged: {
        if (holdPlayback && playing) {
            player.pause();
            _held = true;
        } else if (!holdPlayback && _held) {
            // Later: a step or a stop may free it only for a moment.
            Qt.callLater(root._resume);
        }
    }
    function _resume() {
        if (holdPlayback || !_held)
            return;
        _held = false;
        player.play();
    }

    Component.onCompleted: {
        const pref = MediaLogic.readPlaybackPreference();
        volume = pref.volume;
        muted = pref.muted;
        _load();
    }
    Component.onDestruction: {
        remember();
        _close();
    }

    Image {
        anchors.fill: parent
        visible: !player.hasFrame
        source: root.posterUrl
        fillMode: Image.PreserveAspectFit
        asynchronous: true
    }

    VideoPlayback {
        id: player
        videoOutput: video
        volume: root.volume
        muted: root.muted || root.forceMuted
        loop: root.loop
        onEnded: root.ended()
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
        // On phones a tap is for the controls (ViewerStage); the bar has Play.
        // Paused with a slideshow, a click plays that on.
        enabled: (!root.holdPlayback || root.playbackToggle !== null) && !Shell.compact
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
