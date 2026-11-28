#pragma once

#include <QHash>
#include <QList>
#include <QString>

namespace panbooru::core
{

/// Port of the pure part of `library-refresh.ts`: decide from successive job snapshots whether
/// work that was already running changed, so the page should reload. Work that appears for the
/// first time never triggers a reload, so a favorites import can queue files without redrawing
/// the gallery on every post. The first snapshot only seeds the state.
class JobChangeTracker
{
public:
    struct Entry {
        QString id;
        QString state;
    };
    /// Entries without an id are ignored. Returns true when a reload is due.
    bool update(const QList<Entry> &current);

private:
    QHash<QString, QString> m_seen;
    bool m_started = false;
};

} // namespace panbooru::core
