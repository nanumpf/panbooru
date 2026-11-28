#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace panbooru::core
{

/// Pure parts of `posted-window.ts`. The network walk (POST /api/source/gelbooru/date-bounds,
/// shared lookups, abort handling) lives outside core; this file has the request body, the
/// NDJSON response handling, progress math and the upstream tag translation.

struct PostedWindow {
    std::optional<qint64> fromId;
    std::optional<qint64> toId;
    bool operator==(const PostedWindow &other) const = default;
};

/// One step of the server's id walk.
struct WindowProgress {
    QString bound; // "from" or "to"
    int bounds = 0;
    int index = 0;
    int step = 0;
    double span = 0;
    double startSpan = 0;
    bool seeded = false;
    QString phase; // "newest" or empty
};

/// Resolved windows stay valid this long; the lookup cache holds at most `lookupCap` entries.
inline constexpr qint64 lookupTtlMs = 10 * 60'000;
inline constexpr int lookupCap = 32;

/// 0..1 for one bound; the span shrinks geometrically so progress follows its logarithm.
double boundFraction(const WindowProgress &progress);
/// Cache key `from|to|timeZone` for a shared lookup.
QString lookupKey(const QString &from, const QString &to, const QString &timeZone);
/// True when a staged range should start a background lookup (valid, non-empty, not inverted).
bool shouldPrefetchWindow(const QString &from, const QString &to);
/// JSON body of the date-bounds request (key order from, to, timeZone?, stream).
QByteArray dateBoundsRequestBody(const QString &from, const QString &to, const QString &timeZone);
/// `id:>=N` / `id:<N` tags for a resolved window. Never written into the visible query.
QStringList postedWindowTags(const PostedWindow &window);

/// Incremental reader for the NDJSON response of the date-bounds request.
class WindowStreamParser
{
public:
    /// Feeds a decoded chunk; returns the progress events completed by it.
    QList<WindowProgress> feed(const QString &chunk);
    /// Ends the stream and returns progress from the final partial line. Sets `failed()` on
    /// malformed JSON, matching the web client where a parse error fails the whole lookup.
    QList<WindowProgress> finish();
    bool failed() const { return m_failed; }
    /// The window from the last `done` event; nullopt when none arrived or the stream failed.
    std::optional<PostedWindow> result() const;

private:
    void handleLine(const QString &line, QList<WindowProgress> &progress);
    QString m_buffer;
    bool m_failed = false;
    bool m_done = false;
    PostedWindow m_window;
};

} // namespace panbooru::core
