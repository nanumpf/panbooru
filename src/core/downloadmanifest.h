#pragma once

#include "core/sidecars.h"

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <optional>

namespace panbooru::core
{

/// The hidden manifest of a download folder (docs/features/search-downloads.md): what was
/// downloaded, with the Panbooru metadata another Panbooru needs to import the folder.
struct DownloadManifest {
    QString name;
    QJsonObject search; ///< {source, query, rating, media, postedFrom, postedTo}
    QList<DownloadedPost> posts;
};

inline constexpr const char *kDownloadManifestFormat = "panbooru-download-1";
inline constexpr const char *kDownloadManifestFile = ".panbooru.json";

QByteArray downloadManifestJson(const DownloadManifest &manifest);
/// Refuses another format, a post without `id` or `file`, a `file` that is not a plain name in
/// the folder, and a manifest that carries `credentials` or `sessions`.
std::optional<DownloadManifest> parseDownloadManifest(const QByteArray &json, QString *error = nullptr);
/// Union by (source, id): `older`'s posts in their order (replaced by `newer`'s version when both
/// have one), then the posts only `newer` has. Name and search come from `newer`.
DownloadManifest mergeManifests(const DownloadManifest &older, const DownloadManifest &newer);

} // namespace panbooru::core
