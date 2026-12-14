#pragma once

#include <QByteArray>
#include <QFileDevice>
#include <QString>
#include <optional>

namespace panbooru::backend
{

/// Files with tags embedded by a download (core/embedxmp.h), on disk. Runs off the GUI thread.

/// Embeds `packet` into the file at `path` in place: JPEG, PNG and GIF are rewritten, an MP4 gets
/// a box appended. Returns true when it embedded and false when the format is not supported or
/// already carries XMP. `*error` is set when writing failed (the file may then be partial).
bool embedXmpInFile(const QString &path, const QByteArray &packet, QFileDevice::FileError *error);

struct EmbeddedOriginal {
    QString md5;
    QString sha256;
    qint64 size = 0;
};

/// The hashes of the original inside a JPEG, PNG, GIF or MP4 that carries an XMP block (the file
/// without it); nullopt when it carries none or cannot be read.
std::optional<EmbeddedOriginal> embeddedOriginal(const QString &path);

/// Writes that original to `to`.
bool writeEmbeddedOriginal(const QString &path, const QString &to);

} // namespace panbooru::backend
