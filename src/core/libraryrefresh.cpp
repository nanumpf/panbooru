#include "core/libraryrefresh.h"

namespace panbooru::core
{

bool JobChangeTracker::update(const QList<Entry> &entries)
{
    QHash<QString, QString> current;
    for (const Entry &entry : entries)
        if (!entry.id.isEmpty())
            current.insert(entry.id, entry.state);
    bool changed = false;
    if (m_started) {
        for (auto it = m_seen.begin(); it != m_seen.end(); ++it) {
            const auto now = current.constFind(it.key());
            if (now == current.constEnd() || *now != it.value())
                changed = true;
        }
    }
    m_seen = current;
    m_started = true;
    return changed;
}

} // namespace panbooru::core
