#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

#include <optional>

namespace panbooru::core
{

/// Pure parts of `tag-meta.ts` plus the tag grouping the web viewer does in `Viewer.svelte`
/// (`groupedTags`): category buckets, their fixed order, name sorting and display names.
/// Fetching (POST /api/source/gelbooru/tags) stays outside core.

struct TagMeta {
    QString category;
    double count = 0;
    bool operator==(const TagMeta &other) const = default;
};

struct TagRow {
    QString name;
    QString category;
    double count = 0;
};

inline constexpr int tagBatchSize = 100;

/// Cache of tag metadata plus the in-flight bookkeeping that makes `ensureTagMeta` fetch each
/// name once. Drive it from the network layer: `planFetch`, send each batch, then `write` the
/// parsed rows and call `finishBatch` (also on failure, so a later call retries).
class TagMetaCache
{
public:
    /// Cached entries for `names` (misses are omitted).
    QHash<QString, TagMeta> read(const QStringList &names) const;
    /// Non-empty names that are not cached, in input order (duplicates kept like the TS).
    QStringList missing(const QStringList &names) const;
    void write(const QList<TagRow> &tags);
    /// Batches of at most `tagBatchSize` names to request now: uncached, de-duplicated, and not
    /// already in flight. Marks them in flight.
    QList<QStringList> planFetch(const QStringList &names);
    /// True when some missing name is already being fetched by another caller.
    bool hasInflight(const QStringList &names) const;
    void finishBatch(const QStringList &names);

private:
    QHash<QString, TagMeta> m_cache;
    QSet<QString> m_inflight;
};

/// JSON body `{"names":[...]}` for the tags endpoint.
QByteArray tagsRequestBody(const QStringList &names);
/// Rows from `{"data":{"tags":[...]}}`; empty on anything unexpected.
QList<TagRow> parseTagsResponse(const QByteArray &json);

struct GroupedTag {
    QString name;
    QString display; // underscores replaced by spaces
    std::optional<double> count;
};

struct TagGroup {
    QString category;
    QString label;
    QList<GroupedTag> tags;
};

/// Category keys and labels in display order.
const QList<std::pair<QString, QString>> &tagGroupOrder();
/// `name` with underscores shown as spaces.
QString tagDisplayName(const QString &name);
/// Groups `names` by known category (unknown or missing becomes "general"), in fixed order,
/// sorted by name with locale-aware comparison; empty groups are omitted.
QList<TagGroup> groupTags(const QStringList &names, const QHash<QString, TagMeta> &known);

} // namespace panbooru::core
