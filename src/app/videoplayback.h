#pragma once

#include <QAudioOutput>
#include <QElapsedTimer>
#include <QMediaPlayer>
#include <QPointer>
#include <QTimer>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

namespace panbooru::app
{

/// One video on screen: what the viewer plays through instead of a bare `QMediaPlayer`.
///
/// Every `load` gets a `QMediaPlayer` of its own. Qt's macOS backend (6.12) is not safe to reuse
/// or delete while it loads: a late load of the previous source can take over the player, and a
/// pending callback uses the freed player item, which aborts the app (selectMediaOption: sent to
/// a freed object). A player that is done with is silenced, detached and deleted once it has
/// settled (`retire`).
///
/// It also keeps playback going: seeks while scrubbing are thinned out, nothing of the place
/// left plays on while a skip loads, a playback that stands
/// still is reported (`stalled`) and started afresh at the same place, and so is one that fails.
class VideoPlayback : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    /// A VideoOutput (anything with a `videoSink`).
    Q_PROPERTY(QObject *videoOutput READ videoOutput WRITE setVideoOutput NOTIFY videoOutputChanged)
    Q_PROPERTY(qreal volume READ volume WRITE setVolume NOTIFY volumeChanged)
    Q_PROPERTY(bool muted READ muted WRITE setMuted NOTIFY mutedChanged)
    /// Starts over at its end (the default); otherwise it stays there and `ended` is emitted.
    Q_PROPERTY(bool loop READ loop WRITE setLoop NOTIFY loopChanged)
    /// Milliseconds. Writing seeks; while a seek is under way this is its target.
    Q_PROPERTY(qint64 position READ position WRITE seek NOTIFY positionChanged)
    Q_PROPERTY(qint64 duration READ duration NOTIFY durationChanged)
    /// Play is on (the video may still be loading or waiting for data).
    Q_PROPERTY(bool playing READ playing NOTIFY playingChanged)
    /// The video can be played: its size and length are known.
    Q_PROPERTY(bool ready READ ready NOTIFY readyChanged)
    /// A picture of the current video is on the video output.
    Q_PROPERTY(bool hasFrame READ hasFrame NOTIFY hasFrameChanged)
    /// Playing, but standing still for want of data.
    Q_PROPERTY(bool stalled READ stalled NOTIFY stalledChanged)
    /// Given up after several attempts; `load` tries again.
    Q_PROPERTY(bool failed READ failed NOTIFY failedChanged)

public:
    explicit VideoPlayback(QObject *parent = nullptr);
    ~VideoPlayback() override;

    /// Shows `url` from `positionMs`, playing or paused. Replaces what was there.
    Q_INVOKABLE void load(const QUrl &url, qint64 positionMs, bool play);
    Q_INVOKABLE void unload();
    Q_INVOKABLE void play();
    Q_INVOKABLE void pause();
    /// Plays from the start, also after its end.
    Q_INVOKABLE void replay();
    Q_INVOKABLE void seek(qint64 positionMs);

    QObject *videoOutput() const { return m_videoOutput; }
    void setVideoOutput(QObject *output);
    qreal volume() const { return m_audio.volume(); }
    void setVolume(qreal volume);
    bool muted() const { return m_audio.isMuted(); }
    void setMuted(bool muted);
    bool loop() const { return m_loop; }
    void setLoop(bool loop);
    qint64 position() const { return m_position; }
    qint64 duration() const { return m_duration; }
    bool playing() const { return m_playing; }
    bool ready() const { return m_ready; }
    bool hasFrame() const { return m_hasFrame; }
    bool stalled() const { return m_stalled; }
    bool failed() const { return m_failed; }

    static constexpr int kSeekIntervalMs = 120; ///< between seeks while scrubbing
    static constexpr int kReadAheadMs = 6000;   ///< more than a backend reads ahead of the picture
    static constexpr int kStallMs = 500;        ///< standing still for this long is a stall
    static constexpr int kRestartMs = 15000;    ///< stalled for this long: start afresh (doubles)
    static constexpr int kMaxRecoveries = 4;    ///< failures in a row before giving up
    /// How long a settled player lives on before it is deleted.
    static constexpr int kRetireMs = 3000;

    void setTestTimings(int restartMs, int recoverMs) { m_restartMs = restartMs, m_recoverMs = recoverMs; }
    QMediaPlayer *testPlayer() const { return m_player; }

Q_SIGNALS:
    void videoOutputChanged();
    void volumeChanged();
    void mutedChanged();
    void loopChanged();
    void ended();
    void positionChanged();
    void durationChanged();
    void playingChanged();
    void readyChanged();
    void hasFrameChanged();
    void stalledChanged();
    void failedChanged();

private:
    void open();
    void retire();
    void statusChanged(QMediaPlayer::MediaStatus status);
    void playerMoved(qint64 position);
    void applySeek();
    void frameArrived(qint64 timeMs);
    void release();
    void recover();
    void watch();
    void setPositionValue(qint64 position);
    /// Assigns and signals when different.
    template <class T> void set(T &field, T value, void (VideoPlayback::*changed)())
    {
        if (field == value)
            return;
        field = value;
        Q_EMIT (this->*changed)();
    }

    QAudioOutput m_audio;
    QPointer<QObject> m_videoOutput;
    QPointer<QVideoSink> m_sink;
    QMediaPlayer *m_player = nullptr; ///< retired rather than deleted
    QUrl m_source;
    qint64 m_position = 0;
    qint64 m_duration = 0;
    qint64 m_seekTo = -1;     ///< not handed to the player yet
    qint64 m_seeking = -1;    ///< handed over; the player still reports this position
    /// The player is held (paused) until its picture at this position arrives, so the place left
    /// is not seen and heard while the one skipped to loads. -1: not held.
    qint64 m_heldFor = -1;
    bool m_heldArrived = false; ///< that picture is there, but another seek was already waiting
    QElapsedTimer m_heldSince;
    bool m_loop = true;
    bool m_atEnd = false; ///< played to its end, and still there
    bool m_playing = false;
    bool m_ready = false;
    bool m_hasFrame = false;
    bool m_stalled = false;
    bool m_failed = false;
    int m_recoveries = 0;
    int m_restarts = 0;
    int m_restartMs = kRestartMs;
    int m_recoverMs = 500;
    QTimer m_seekTimer;
    QTimer m_watch;
    QTimer m_recover;
    QElapsedTimer m_moved;     ///< since the position last changed by playing
    QElapsedTimer m_playedFor; ///< since playback last started moving again
};

} // namespace panbooru::app
