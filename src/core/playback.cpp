#include "core/playback.h"

#include "core/squircle.h"

#include <algorithm>
#include <cmath>

namespace panbooru::core
{

std::optional<double> PlaybackPositions::saved(const QString &id) const
{
    const auto found = m_positions.constFind(id);
    if (found == m_positions.constEnd())
        return std::nullopt;
    return *found;
}

void PlaybackPositions::save(const QString &id, double time)
{
    if (std::isfinite(time) && time > 0)
        m_positions.insert(id, time);
}

PlaybackPreference readPlaybackPreference(const std::optional<QString> &volumeText,
                                          const std::optional<QString> &mutedText)
{
    // JavaScript `Number(value)`: null and blank read as 0, unparseable text as NaN.
    double volume = 0;
    if (volumeText) {
        const QString trimmed = volumeText->trimmed();
        if (!trimmed.isEmpty()) {
            bool ok = false;
            volume = trimmed.toDouble(&ok);
            if (!ok)
                volume = std::nan("");
        }
    }
    PlaybackPreference preference;
    preference.volume = std::isfinite(volume) ? std::min(1.0, std::max(0.0, volume)) : 1.0;
    preference.muted = mutedText && *mutedText == QStringLiteral("1");
    return preference;
}

std::pair<QString, QString> serializePlaybackPreference(double volume, bool muted)
{
    return {jsNumber(volume), muted ? QStringLiteral("1") : QStringLiteral("0")};
}

} // namespace panbooru::core
