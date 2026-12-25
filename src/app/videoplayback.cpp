#include "videoplayback.h"

#include <QVariant>
#include <QVideoFrame>
#include <QVideoSink>

namespace panbooru::app
{

VideoPlayback::VideoPlayback(QObject *parent) : QObject(parent)
{
    m_seekTimer.setSingleShot(true);
    m_seekTimer.setInterval(kSeekIntervalMs);
    connect(&m_seekTimer, &QTimer::timeout, this, &VideoPlayback::applySeek);
    m_watch.setInterval(100);
    connect(&m_watch, &QTimer::timeout, this, &VideoPlayback::watch);
    m_recover.setSingleShot(true);
    connect(&m_recover, &QTimer::timeout, this, &VideoPlayback::open);
    connect(&m_audio, &QAudioOutput::volumeChanged, this, &VideoPlayback::volumeChanged);
    connect(&m_audio, &QAudioOutput::mutedChanged, this, &VideoPlayback::mutedChanged);
}

VideoPlayback::~VideoPlayback()
{
    retire();
}

void VideoPlayback::setVideoOutput(QObject *output)
{
    if (m_videoOutput == output)
        return;
    if (m_sink)
        m_sink->disconnect(this);
    m_videoOutput = output;
    m_sink = output ? output->property("videoSink").value<QVideoSink *>() : nullptr;
    if (m_sink) {
        connect(m_sink, &QVideoSink::videoFrameChanged, this, [this](const QVideoFrame &frame) {
            if (!frame.isValid() || !m_player)
                return;
            set(m_hasFrame, true, &VideoPlayback::hasFrameChanged);
            frameArrived(frame.startTime() < 0 ? -1 : frame.startTime() / 1000);
        });
    }
    if (m_player)
        m_player->setVideoSink(m_sink);
    Q_EMIT videoOutputChanged();
}

void VideoPlayback::setVolume(qreal volume)
{
    m_audio.setVolume(float(volume));
}

void VideoPlayback::setMuted(bool muted)
{
    m_audio.setMuted(muted);
}

void VideoPlayback::setLoop(bool loop)
{
    if (loop == m_loop)
        return;
    m_loop = loop;
    if (m_player) {
        m_player->setLoops(loop ? QMediaPlayer::Infinite : QMediaPlayer::Once);
        // Qt's FFmpeg player reads seconds ahead (4 s in 6.12): close to the end it has the next round
        // already and would still play it. A seek to where it is drops that.
        if (!loop && m_ready && !m_atEnd && m_duration - m_position < kReadAheadMs)
            m_player->setPosition(m_heldFor >= 0 ? m_heldFor : m_player->position());
    }
    Q_EMIT loopChanged();
}

void VideoPlayback::load(const QUrl &url, qint64 positionMs, bool play)
{
    unload();
    if (url.isEmpty())
        return;
    m_source = url;
    setPositionValue(qMax<qint64>(0, positionMs));
    set(m_playing, play, &VideoPlayback::playingChanged);
    open();
}

void VideoPlayback::unload()
{
    retire();
    set(m_hasFrame, false, &VideoPlayback::hasFrameChanged);
    if (m_sink)
        m_sink->setVideoFrame({});
    m_source.clear();
    m_recover.stop();
    m_recoveries = 0;
    m_restarts = 0;
    set(m_failed, false, &VideoPlayback::failedChanged);
    set(m_playing, false, &VideoPlayback::playingChanged);
    set(m_duration, qint64(0), &VideoPlayback::durationChanged);
    setPositionValue(0);
}

/// Plays `m_source` from `m_position` in a new player.
void VideoPlayback::open()
{
    retire();
    if (m_source.isEmpty())
        return;
    m_player = new QMediaPlayer; // no parent: `retire` decides when it goes
    m_player->setAudioOutput(&m_audio);
    m_player->setVideoSink(m_sink);
    m_player->setLoops(m_loop ? QMediaPlayer::Infinite : QMediaPlayer::Once);
    connect(m_player, &QMediaPlayer::mediaStatusChanged, this, &VideoPlayback::statusChanged);
    connect(m_player, &QMediaPlayer::positionChanged, this, &VideoPlayback::playerMoved);
    connect(m_player, &QMediaPlayer::durationChanged, this, [this](qint64 duration) {
        if (duration > 0) // 0 while a restarted player loads
            set(m_duration, duration, &VideoPlayback::durationChanged);
    });
    // Queued: recovering replaces the player, which must not happen inside its own signal.
    connect(m_player, &QMediaPlayer::errorOccurred, this, [this, player = m_player] {
        if (player == m_player)
            recover();
    }, Qt::QueuedConnection);
    m_moved.start();
    m_playedFor.invalidate();
    m_watch.start();
    m_player->setSource(m_source);
}

/// Lets go of the player: silent and detached now, deleted once that is safe. Its last picture
/// stays up (`unload` clears it), so a restart does not blink.
void VideoPlayback::retire()
{
    m_seekTimer.stop();
    m_watch.stop();
    m_seekTo = m_seeking = m_heldFor = -1;
    m_atEnd = false;
    set(m_ready, false, &VideoPlayback::readyChanged);
    set(m_stalled, false, &VideoPlayback::stalledChanged);
    if (!m_player)
        return;
    QMediaPlayer *player = std::exchange(m_player, nullptr);
    player->disconnect(this);
    player->pause();
    player->setVideoSink(nullptr);
    player->setAudioOutput(nullptr);
    // Not while it loads (its source failing or finishing ends that), and a moment later, when
    // the backend's own callbacks are through. At quit the event loop is gone and it just leaks.
    auto settled = [player, queued = false]() mutable {
        if (queued || player->mediaStatus() == QMediaPlayer::LoadingMedia)
            return;
        queued = true;
        QTimer::singleShot(kRetireMs, player, &QObject::deleteLater);
    };
    if (player->mediaStatus() == QMediaPlayer::LoadingMedia)
        connect(player, &QMediaPlayer::mediaStatusChanged, player, settled);
    else
        settled();
}

void VideoPlayback::statusChanged(QMediaPlayer::MediaStatus status)
{
    if (status == QMediaPlayer::EndOfMedia && m_ready && !m_loop) {
        m_atEnd = true;
        m_seekTimer.stop();
        m_seekTo = m_seeking = m_heldFor = -1;
        // The player is not paused: on macOS that takes it back to its first picture.
        const bool played = m_playing;
        m_playedFor.invalidate();
        set(m_playing, false, &VideoPlayback::playingChanged);
        set(m_stalled, false, &VideoPlayback::stalledChanged);
        if (played)
            Q_EMIT ended();
        return;
    }
    if (m_ready || (status != QMediaPlayer::LoadedMedia && status != QMediaPlayer::BufferedMedia))
        return;
    set(m_ready, true, &VideoPlayback::readyChanged);
    if (!m_player)
        return; // a handler of readyChanged moved on
    m_moved.start();
    if (m_position > 0) {
        m_seekTo = m_position;
        applySeek();
    }
    // Pausing also makes the backend draw the frame it stands on.
    if (m_playing)
        m_player->play();
    else
        m_player->pause();
}

void VideoPlayback::playerMoved(qint64 position)
{
    if (!m_ready || m_atEnd || m_seekTo >= 0)
        return; // loading, or the user is ahead of the player
    if (m_seeking >= 0) {
        if (position == m_seeking)
            return; // still on its way
        m_seeking = -1;
    }
    if (position == m_position)
        return;
    setPositionValue(position);
    m_moved.start();
    if (m_playing && !m_playedFor.isValid())
        m_playedFor.start();
    set(m_stalled, false, &VideoPlayback::stalledChanged);
}

void VideoPlayback::play()
{
    if (m_source.isEmpty() || m_failed)
        return;
    set(m_playing, true, &VideoPlayback::playingChanged);
    m_moved.start();
    if (m_atEnd) { // a new player: the backends differ in what one does after its end
        setPositionValue(0);
        open();
        return;
    }
    if (m_player && m_ready && m_heldFor < 0)
        m_player->play();
}

void VideoPlayback::pause()
{
    set(m_playing, false, &VideoPlayback::playingChanged);
    set(m_stalled, false, &VideoPlayback::stalledChanged);
    m_playedFor.invalidate();
    m_heldFor = -1; // paused for real
    if (m_player && m_ready && !m_atEnd)
        m_player->pause();
}

void VideoPlayback::replay()
{
    if (!m_atEnd)
        seek(0);
    play();
}

void VideoPlayback::seek(qint64 positionMs)
{
    if (m_source.isEmpty())
        return;
    qint64 target = qMax<qint64>(0, positionMs);
    if (m_duration > 0)
        target = qMin(target, m_duration);
    setPositionValue(target);
    m_moved.start();
    m_playedFor.invalidate();
    if (!m_ready)
        return; // `statusChanged` starts there
    m_atEnd = false;
    m_seekTo = target;
    if (!m_seekTimer.isActive())
        applySeek();
}

void VideoPlayback::applySeek()
{
    if (m_seekTo < 0 || !m_player)
        return;
    // Back to the place whose picture is already there: the player would not send it again.
    if (m_heldArrived && m_heldFor == m_seekTo) {
        m_seekTo = -1;
        release();
        return;
    }
    // The same when it stands there already (a second skip to one place, or to the start of a video
    // that was just started): held for a picture that never comes, it would freeze.
    if (m_heldFor < 0 && m_player->position() == m_seekTo) {
        m_seekTo = -1;
        return;
    }
    // Until the seek lands the player would carry on where it was, picture and sound. With a
    // video output its picture tells when it has landed; without one there is nothing to wait for.
    if (m_playing && m_sink) {
        if (m_heldFor < 0)
            m_player->pause(); // reports its old position: ignored while m_seekTo is set
        m_heldFor = m_seekTo;
        m_heldArrived = false;
        m_heldSince.start();
    }
    m_seeking = std::exchange(m_seekTo, -1);
    m_player->setPosition(m_seeking);
    m_seekTimer.start(); // the next one waits
}

void VideoPlayback::frameArrived(qint64 timeMs)
{
    if (m_heldFor < 0)
        return;
    // A picture of the place skipped to. One still on its way from the place left has another
    // time and comes at once; a paused player sends no more of those.
    const bool there = (timeMs >= 0 && qAbs(timeMs - m_heldFor) < 2000) || m_heldSince.elapsed() > 400;
    if (!there)
        return;
    m_heldArrived = true;
    if (m_seekTo < 0) // else `applySeek` decides
        release();
}

void VideoPlayback::release()
{
    if (m_heldFor < 0)
        return;
    m_heldFor = -1;
    if (m_playing && m_player && m_ready)
        m_player->play();
}

/// After an error: the same place in a new player, a few times.
void VideoPlayback::recover()
{
    // A file on disk does not get better by waiting.
    if (m_recoveries >= (m_source.isLocalFile() ? 1 : kMaxRecoveries)) {
        retire();
        set(m_playing, false, &VideoPlayback::playingChanged);
        set(m_failed, true, &VideoPlayback::failedChanged);
        return;
    }
    const int wait = m_recoverMs << m_recoveries;
    ++m_recoveries;
    retire();
    m_recover.start(wait);
}

void VideoPlayback::watch()
{
    if (!m_playing || !m_ready)
        return;
    const qint64 still = m_moved.elapsed();
    if (still < kStallMs) {
        if (m_playedFor.isValid() && m_playedFor.elapsed() > 5000)
            m_recoveries = m_restarts = 0; // healthy again
        return;
    }
    m_playedFor.invalidate();
    set(m_stalled, true, &VideoPlayback::stalledChanged);
    // Usually the network is slow and the player carries on by itself. If it lost its way, a new
    // one finds everything downloaded so far still there.
    if (still > (qint64(m_restartMs) << qMin(m_restarts, 4))) {
        ++m_restarts;
        open();
    }
}

void VideoPlayback::setPositionValue(qint64 position)
{
    set(m_position, position, &VideoPlayback::positionChanged);
}

} // namespace panbooru::app
