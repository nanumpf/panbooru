#pragma once

#include <QByteArray>
#include <QImage>
#include <QString>
#include <atomic>

namespace panbooru::backend
{

/// The longest side of what is sent to SauceNAO, and of the picture the lookup window shows.
constexpr int kLookupSide = 1000;

/// A file to look up. Built off the GUI thread; the path is not kept.
struct LookupImage {
    enum class Kind { Unreadable, Image, Video };
    Kind kind = Kind::Unreadable;
    QString md5;           ///< of the file, lower case; empty when unreadable
    bool tooLarge = false; ///< an image over the decode limits: only its md5 is known
    QImage picture;        ///< `lookupPicture` of an image; null for a video or when too large
};

/// Hashes and decodes the file. Images are recognized by content, animations give their first
/// frame, EXIF rotation is applied. Sets `Kind::Unreadable` for a folder, an empty file and
/// anything that is no image or video. Returns early (Unreadable) once `cancelled` is true.
LookupImage prepareLookupFile(const QString &path, const std::atomic_bool &cancelled);

/// `image` in sRGB on white, at most `kLookupSide` on its longest side, holding nothing but its
/// pixels: no texts, color profile or resolution.
QImage lookupPicture(const QImage &image);
/// `picture` (from `lookupPicture`) as the JPEG that is sent.
QByteArray lookupJpeg(const QImage &picture);

} // namespace panbooru::backend
