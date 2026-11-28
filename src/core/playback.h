#pragma once

#include <QHash>
#include <QString>

#include <optional>

namespace panbooru::core
{

/// Port of `playback.ts`: per-session resume positions and the stored volume/mute preference.
/// Storage (localStorage in the web client, QSettings here) stays outside core; pass the raw
/// stored strings in and write the serialized strings out.

inline constexpr const char *volumeKey = "panbooru.volume";
inline constexpr const char *mutedKey = "panbooru.muted";

/// Resume positions by post id, kept for the session only.
class PlaybackPositions
{
public:
    std::optional<double> saved(const QString &id) const;
    /// Ignores non-finite and non-positive times.
    void save(const QString &id, double time);

private:
    QHash<QString, double> m_positions;
};

struct PlaybackPreference {
    double volume = 1;
    bool muted = false;
};

/// Mirrors the web client exactly, including that a missing volume reads as `Number(null)` = 0.
/// Unparseable text falls back to 1; the result is clamped to 0..1. Muted is true only for "1".
PlaybackPreference readPlaybackPreference(const std::optional<QString> &volume,
                                          const std::optional<QString> &muted);
/// Strings to store for volume and muted.
std::pair<QString, QString> serializePlaybackPreference(double volume, bool muted);

} // namespace panbooru::core
