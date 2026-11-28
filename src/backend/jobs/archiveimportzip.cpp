#include "archiveimportzip.h"

#include <QtEndian>

#include <zlib.h>

namespace panbooru::backend::jobs
{
namespace
{
constexpr quint32 kLocalSig = 0x04034b50;
constexpr quint32 kCentralSig = 0x02014b50;
constexpr quint32 kEndSig = 0x06054b50;
constexpr quint32 kZip64EndSig = 0x06064b50;
constexpr quint32 kZip64LocatorSig = 0x07064b50;
constexpr qint64 kChunk = 256 * 1024;

quint16 u16(const char *p) { return qFromLittleEndian<quint16>(reinterpret_cast<const uchar *>(p)); }
quint32 u32(const char *p) { return qFromLittleEndian<quint32>(reinterpret_cast<const uchar *>(p)); }
quint64 u64(const char *p) { return qFromLittleEndian<quint64>(reinterpret_cast<const uchar *>(p)); }

bool fail(QString *error, const QString &message)
{
    if (error)
        *error = message;
    return false;
}
} // namespace

bool ZipReader::open(const QString &path, QString *error)
{
    m_entries.clear();
    m_file.close();
    m_file.setFileName(path);
    if (!m_file.open(QIODevice::ReadOnly))
        return fail(error, QStringLiteral("Archive could not be opened"));
    const qint64 fileSize = m_file.size();
    if (fileSize < 22)
        return fail(error, QStringLiteral("Archive is not a ZIP file"));

    // The end-of-central-directory record sits in the last 64 KiB + 22 bytes (comment is variable).
    const qint64 tail = qMin<qint64>(fileSize, 22 + 65535);
    m_file.seek(fileSize - tail);
    const QByteArray buffer = m_file.read(tail);
    int end = -1;
    for (int i = int(buffer.size()) - 22; i >= 0; --i) {
        if (u32(buffer.constData() + i) == kEndSig) {
            end = i;
            break;
        }
    }
    if (end < 0)
        return fail(error, QStringLiteral("Archive is not a ZIP file"));
    const char *e = buffer.constData() + end;
    quint64 count = u16(e + 10);
    quint64 cdSize = u32(e + 12);
    quint64 cdOffset = u32(e + 16);

    if (count == 0xFFFF || cdSize == 0xFFFFFFFF || cdOffset == 0xFFFFFFFF) {
        // ZIP64: the locator sits right before the end record and points at the ZIP64 record.
        const qint64 locatorAt = fileSize - tail + end - 20;
        if (locatorAt < 0)
            return fail(error, QStringLiteral("Archive is damaged"));
        m_file.seek(locatorAt);
        const QByteArray locator = m_file.read(20);
        if (locator.size() < 20 || u32(locator.constData()) != kZip64LocatorSig)
            return fail(error, QStringLiteral("Archive is damaged"));
        const quint64 recordAt = u64(locator.constData() + 8);
        if (recordAt > quint64(fileSize) || !m_file.seek(qint64(recordAt)))
            return fail(error, QStringLiteral("Archive is damaged"));
        const QByteArray record = m_file.read(56);
        if (record.size() < 56 || u32(record.constData()) != kZip64EndSig)
            return fail(error, QStringLiteral("Archive is damaged"));
        count = u64(record.constData() + 32);
        cdSize = u64(record.constData() + 40);
        cdOffset = u64(record.constData() + 48);
    }
    if (cdOffset > quint64(fileSize) || cdSize > quint64(fileSize) || cdOffset + cdSize > quint64(fileSize))
        return fail(error, QStringLiteral("Archive is damaged"));
    return readCentralDirectory(qint64(cdOffset), qint64(cdSize), count, error);
}

bool ZipReader::readCentralDirectory(qint64 offset, qint64 size, quint64 count, QString *error)
{
    if (!m_file.seek(offset))
        return fail(error, QStringLiteral("Archive is damaged"));
    const QByteArray cd = m_file.read(size);
    if (cd.size() != size)
        return fail(error, QStringLiteral("Archive is damaged"));
    qint64 at = 0;
    for (quint64 n = 0; n < count; ++n) {
        if (at + 46 > cd.size() || u32(cd.constData() + at) != kCentralSig)
            return fail(error, QStringLiteral("Archive is damaged"));
        const char *p = cd.constData() + at;
        const quint16 flags = u16(p + 8);
        ZipEntry entry;
        entry.method = u16(p + 10);
        entry.crc = u32(p + 16);
        entry.compressedSize = u32(p + 20);
        entry.size = u32(p + 24);
        const quint16 nameLen = u16(p + 28);
        const quint16 extraLen = u16(p + 30);
        const quint16 commentLen = u16(p + 32);
        entry.localOffset = u32(p + 42);
        if (at + 46 + nameLen + extraLen + commentLen > cd.size())
            return fail(error, QStringLiteral("Archive is damaged"));
        entry.name = QString::fromUtf8(p + 46, nameLen);
        entry.directory = entry.name.endsWith(QLatin1Char('/'));
        if (flags & 1)
            return fail(error, QStringLiteral("Encrypted archives are not supported"));

        // ZIP64 extra field: only the fields that overflowed are present, in this order.
        const char *extra = p + 46 + nameLen;
        qint64 x = 0;
        while (x + 4 <= extraLen) {
            const quint16 id = u16(extra + x);
            const quint16 len = u16(extra + x + 2);
            if (x + 4 + len > extraLen)
                break;
            if (id == 0x0001) {
                const char *f = extra + x + 4;
                int used = 0;
                auto take = [&](quint64 *dst, bool wanted) {
                    if (wanted && used + 8 <= len) {
                        *dst = u64(f + used);
                        used += 8;
                    }
                };
                take(&entry.size, entry.size == 0xFFFFFFFF);
                take(&entry.compressedSize, entry.compressedSize == 0xFFFFFFFF);
                take(&entry.localOffset, entry.localOffset == 0xFFFFFFFF);
            }
            x += 4 + len;
        }
        m_entries.append(entry);
        at += 46 + nameLen + extraLen + commentLen;
    }
    return true;
}

const ZipEntry *ZipReader::find(const QString &name) const
{
    for (const ZipEntry &e : m_entries)
        if (e.name == name)
            return &e;
    return nullptr;
}

bool ZipReader::extract(const ZipEntry &entry, const Sink &sink, QString *error)
{
    if (entry.method != 0 && entry.method != 8)
        return fail(error, QStringLiteral("Archive entry uses an unsupported compression method"));
    if (!m_file.seek(qint64(entry.localOffset)))
        return fail(error, QStringLiteral("Archive is damaged"));
    const QByteArray header = m_file.read(30);
    if (header.size() < 30 || u32(header.constData()) != kLocalSig)
        return fail(error, QStringLiteral("Archive is damaged"));
    const qint64 dataAt = qint64(entry.localOffset) + 30 + u16(header.constData() + 26) +
                          u16(header.constData() + 28);
    if (!m_file.seek(dataAt))
        return fail(error, QStringLiteral("Archive is damaged"));

    quint64 remaining = entry.compressedSize;
    quint64 produced = 0;
    uLong crc = crc32(0L, Z_NULL, 0);
    QByteArray in(int(kChunk), Qt::Uninitialized);
    QByteArray out(int(kChunk), Qt::Uninitialized);

    const auto emitBytes = [&](const char *data, qint64 size) {
        if (size <= 0)
            return true;
        produced += quint64(size);
        if (produced > entry.size) // more than declared: refuse (decompression bomb)
            return false;
        crc = crc32(crc, reinterpret_cast<const Bytef *>(data), uInt(size));
        return sink(data, size);
    };

    if (entry.method == 0) {
        if (entry.compressedSize != entry.size)
            return fail(error, QStringLiteral("Archive is damaged"));
        while (remaining > 0) {
            const qint64 got = m_file.read(in.data(), qint64(qMin<quint64>(remaining, kChunk)));
            if (got <= 0)
                return fail(error, QStringLiteral("Archive is damaged"));
            remaining -= quint64(got);
            if (!emitBytes(in.constData(), got))
                return fail(error, QStringLiteral("Archive entry is larger than declared"));
        }
    } else {
        z_stream z{};
        if (inflateInit2(&z, -MAX_WBITS) != Z_OK)
            return fail(error, QStringLiteral("Archive could not be read"));
        int status = Z_OK;
        bool aborted = false;
        while (status != Z_STREAM_END && !aborted) {
            if (z.avail_in == 0) {
                const qint64 got = remaining == 0
                                       ? 0
                                       : m_file.read(in.data(), qint64(qMin<quint64>(remaining, kChunk)));
                if (got <= 0) {
                    inflateEnd(&z);
                    return fail(error, QStringLiteral("Archive is damaged"));
                }
                remaining -= quint64(got);
                z.next_in = reinterpret_cast<Bytef *>(in.data());
                z.avail_in = uInt(got);
            }
            z.next_out = reinterpret_cast<Bytef *>(out.data());
            z.avail_out = uInt(out.size());
            status = inflate(&z, Z_NO_FLUSH);
            if (status != Z_OK && status != Z_STREAM_END) {
                inflateEnd(&z);
                return fail(error, QStringLiteral("Archive is damaged"));
            }
            if (!emitBytes(out.constData(), qint64(out.size()) - z.avail_out))
                aborted = true;
        }
        inflateEnd(&z);
        if (aborted)
            return fail(error, QStringLiteral("Archive entry is larger than declared"));
    }
    if (produced != entry.size)
        return fail(error, QStringLiteral("Archive is damaged"));
    if (quint32(crc) != entry.crc)
        return fail(error, QStringLiteral("Archive entry failed its checksum"));
    return true;
}

bool ZipReader::readAll(const ZipEntry &entry, QByteArray *out, qint64 maxBytes, QString *error)
{
    if (entry.size > quint64(maxBytes))
        return fail(error, QStringLiteral("Archive entry is too large"));
    out->clear();
    out->reserve(int(entry.size));
    return extract(entry,
                   [out](const char *data, qint64 size) {
                       out->append(data, int(size));
                       return true;
                   },
                   error);
}

} // namespace panbooru::backend::jobs
