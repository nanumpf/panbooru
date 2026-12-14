#include "embeddedfile.h"

#include "core/embedxmp.h"

#include <QCryptographicHash>
#include <QFile>
#include <QSaveFile>

namespace panbooru::backend
{

namespace
{
QString hex(QCryptographicHash &hash)
{
    return QString::fromLatin1(hash.result().toHex());
}

/// The original's bytes (JPEG, PNG, GIF) or, for an MP4, its length; neither when the file
/// carries no XMP block.
struct Original {
    std::optional<QByteArray> bytes;
    std::optional<qint64> mp4Length;
};

Original originalOf(QFile &f)
{
    Original out;
    const QByteArray head = f.peek(8);
    if (core::looksLikeMp4(head))
        out.mp4Length = core::mp4WithoutXmp(f);
    else if (head.startsWith("\xff\xd8") || head.startsWith("\x89PNG") || head.startsWith("GIF8"))
        out.bytes = core::stripXmp(f.readAll());
    return out;
}

/// Feeds the first `length` bytes of `f` to the hashes.
bool hashPrefix(QFile &f, qint64 length, QCryptographicHash &md5, QCryptographicHash &sha)
{
    if (!f.seek(0))
        return false;
    QByteArray chunk;
    while (length > 0) {
        chunk = f.read(qMin<qint64>(length, 1 << 20));
        if (chunk.isEmpty())
            return false;
        md5.addData(chunk);
        sha.addData(chunk);
        length -= chunk.size();
    }
    return true;
}
} // namespace

bool embedXmpInFile(const QString &path, const QByteArray &packet, QFileDevice::FileError *error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadWrite)) {
        *error = f.error();
        return false;
    }
    if (core::looksLikeMp4(f.peek(8))) {
        const auto box = core::mp4XmpBox(f, packet);
        if (!box)
            return false;
        if (!f.seek(f.size()) || f.write(*box) != box->size() || !f.flush()) {
            *error = f.error() == QFileDevice::NoError ? QFileDevice::WriteError : f.error();
            return false;
        }
        return true;
    }
    // Only images are read whole; anything else (WebM, say) is left without reading it.
    const QByteArray head = f.peek(6);
    if (!head.startsWith("\xff\xd8") && !head.startsWith("\x89PNG") && !head.startsWith("GIF8"))
        return false;
    const auto embedded = core::embedXmp(f.readAll(), packet);
    f.close();
    if (!embedded)
        return false;
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly) || out.write(*embedded) < 0 || !out.commit()) {
        *error = out.error() == QFileDevice::NoError ? QFileDevice::WriteError : out.error();
        return false;
    }
    return true;
}

std::optional<EmbeddedOriginal> embeddedOriginal(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return std::nullopt;
    const Original original = originalOf(f);
    QCryptographicHash md5(QCryptographicHash::Md5);
    QCryptographicHash sha(QCryptographicHash::Sha256);
    EmbeddedOriginal out;
    if (original.bytes) {
        md5.addData(*original.bytes);
        sha.addData(*original.bytes);
        out.size = original.bytes->size();
    } else if (original.mp4Length) {
        if (!hashPrefix(f, *original.mp4Length, md5, sha))
            return std::nullopt;
        out.size = *original.mp4Length;
    } else {
        return std::nullopt;
    }
    out.md5 = hex(md5);
    out.sha256 = hex(sha);
    return out;
}

bool writeEmbeddedOriginal(const QString &path, const QString &to)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const Original original = originalOf(f);
    QFile out(to);
    if (!out.open(QIODevice::WriteOnly))
        return false;
    if (original.bytes)
        return out.write(*original.bytes) == original.bytes->size();
    if (!original.mp4Length || !f.seek(0))
        return false;
    for (qint64 left = *original.mp4Length; left > 0;) {
        const QByteArray chunk = f.read(qMin<qint64>(left, 1 << 20));
        if (chunk.isEmpty() || out.write(chunk) != chunk.size())
            return false;
        left -= chunk.size();
    }
    return true;
}

} // namespace panbooru::backend
