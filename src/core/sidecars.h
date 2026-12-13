#pragma once

#include <QByteArray>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>

namespace panbooru::core
{

/// One post written by a search download (docs/features/search-downloads.md). Holds only
/// whitelisted, public fields: never an upstream file URL, a local path or a credential.
struct DownloadedPost {
    QString source = QStringLiteral("gelbooru");
    QString id;
    QString md5;
    QString sha256;
    QString mime;
    QString rating;
    double score = 0;
    double width = 0;
    double height = 0;
    qint64 size = 0;
    /// Categories in the order artist, character, copyright, meta, general, then any other;
    /// empty categories left out.
    QList<QPair<QString, QStringList>> tags;
    QString file;          ///< The original's name in the download folder.
    QStringList sidecars;  ///< Names of its sidecar files.
    /// The tags are embedded in `file` (`embedXmp`): md5, sha256 and size describe the original,
    /// which `stripXmp` of the file gives back.
    bool embedded = false;
};

/// `https://gelbooru.com/index.php?page=post&s=view&id=<id>` (public, built from the id).
QString postPageUrl(const QString &id);
/// gallery-dl-shaped JSON with a `panbooru` object.
QByteArray sidecarJson(const DownloadedPost &post);
/// XMP with `dc:subject`, `digiKam:TagsList`, `lr:hierarchicalSubject` and `xmp:Identifier`
/// (`md5:<hex>`, `<source>:<id>`).
QByteArray sidecarXmp(const DownloadedPost &post);
/// One tag per line with Hydrus namespaces, then `rating:<rating>`.
QByteArray sidecarText(const DownloadedPost &post);
/// `json xmp txt`: the sidecar kinds and their file extensions.
QStringList sidecarKinds();
/// The sidecar of `kind` for `post`; empty for an unknown kind.
QByteArray sidecarFor(const QString &kind, const DownloadedPost &post);

} // namespace panbooru::core
