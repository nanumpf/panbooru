#pragma once

#include <QHash>
#include <QString>
#include <optional>

namespace panbooru::core
{

/// Port of the timing logic in `toast.svelte.ts`. A toast stays up for its duration; hovering or
/// focusing it holds it open, and after the pointer leaves it stays at least `kToastResumeMin`.
/// The class only does the arithmetic; the UI owns the real timers and calls `expire` when one
/// fires. All times are milliseconds from any monotonic clock.
inline constexpr int kDefaultToastDuration = 4500;
inline constexpr int kToastResumeMin = 1500;

class ToastTimers
{
public:
    /// Start or restart a toast's countdown. Returns the delay to schedule.
    int arm(const QString &id, int durationMs, qint64 nowMs);
    /// Hold the toast open; no-op when it is not counting down.
    void pause(const QString &id, qint64 nowMs);
    /// Let a held toast run out again. Returns the delay to schedule, or nothing when the toast is
    /// unknown or already counting down.
    std::optional<int> resume(const QString &id, qint64 nowMs);
    void dismiss(const QString &id);
    bool running(const QString &id) const;
    /// Milliseconds left when paused (or the armed duration right after `arm`).
    std::optional<qint64> remaining(const QString &id) const;

private:
    struct State {
        qint64 left = 0;
        qint64 since = 0;
        bool running = false;
    };
    QHash<QString, State> m_states;
};

} // namespace panbooru::core
