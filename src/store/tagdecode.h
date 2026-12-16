#pragma once

#include <QSqlDatabase>
#include <QString>

namespace panbooru::store
{

/// What `decodeStoredTags` changed.
struct TagDecodeStats {
    int snapshots = 0; ///< Post snapshots and pending import entries whose tags were decoded.
    int hashes = 0;    ///< Saved items whose `metadata_hash` was recomputed.
    int merged = 0;    ///< Duplicate saved items merged into an older one and deleted.
    int tagNames = 0;  ///< Rows of `source_tags` and `tag_safety` renamed or dropped.
};

/// Decodes the HTML entities Gelbooru leaves in tag names (`girls&#039;_frontline`) everywhere a
/// library stores post tags or tag names, as `normalizePosts` decodes them since 22a26db: the tags
/// of every post snapshot (recomputing `saved_items.metadata_hash` of the item's current
/// snapshot), the metadata of pending favorites-import entries, the posts in workspace
/// checkpoints, and the names in `source_tags` and `tag_safety`.
///
/// An item whose stored hash cannot be reproduced from its snapshot keeps its hash (its tags are
/// still decoded). When the decoded hash already belongs to another item (the post was saved once
/// escaped and once decoded), the two are merged: the older item (`saved_at`, then id) stays; the
/// favorite, album memberships, removal memberships, notes, cover slots, checkpoint references and
/// the original (media or download job) of the newer one move to it, and the newer item is
/// deleted. No media object or file is ever deleted: two items holding different originals are
/// not merged.
///
/// Schema migration 11 runs it; the legacy importer runs it after copying. Caller owns the
/// transaction.
bool decodeStoredTags(QSqlDatabase &db, QString *error = nullptr, TagDecodeStats *stats = nullptr);

} // namespace panbooru::store
