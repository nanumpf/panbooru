#include "zipwriter.h"

#include <QDateTime>
#include <QFileInfo>
#include <zlib.h>

namespace panbooru::backend
{

namespace
{
void put16(QByteArray &b, quint16 v)
{
    b.append(char(v & 0xff));
    b.append(char(v >> 8));
}
void put32(QByteArray &b, quint32 v)
{
    for (int i = 0; i < 4; ++i)
        b.append(char((v >> (8 * i)) & 0xff));
}
quint16 get16(const QByteArray &b, qsizetype p)
{
    return quint16(quint8(b[p]) | (quint8(b[p + 1]) << 8));
}
quint32 get32(const QByteArray &b, qsizetype p)
{
    return quint32(get16(b, p)) | (quint32(get16(b, p + 2)) << 16);
}
void dosTime(const QDateTime &t, quint16 *time, quint16 *date)
{
    const QDateTime l = t.isValid() ? t.toLocalTime() : QDateTime::currentDateTime();
    const int year = std::max(1980, l.date().year());
    *time = quint16((l.time().hour() << 11) | (l.time().minute() << 5) | (l.time().second() / 2));
    *date = quint16(((year - 1980) << 9) | (l.date().month() << 5) | l.date().day());
}
} // namespace

ZipWriter::~ZipWriter()
{
    if (m_file.isOpen())
        m_file.close();
}

bool ZipWriter::safeName(const QString &name)
{
    return !name.isEmpty() && !name.startsWith(QLatin1Char('/')) &&
           !name.contains(QLatin1Char('\\')) && !name.contains(QLatin1String("..")) &&
           name.toUtf8().size() < 65535;
}

bool ZipWriter::fail(const QString &message)
{
    if (m_error.isEmpty())
        m_error = message;
    return false;
}

bool ZipWriter::open(const QString &path)
{
    m_file.setFileName(path);
    if (!m_file.open(QIODevice::ReadWrite | QIODevice::Truncate))
        return fail(QStringLiteral("Cannot create the archive"));
    return true;
}

bool ZipWriter::writeHeader(const Entry &e)
{
    QByteArray h;
    put32(h, 0x04034b50);
    put16(h, 20);
    put16(h, 0x0800); // UTF-8 names
    put16(h, e.method);
    put16(h, e.dosTime);
    put16(h, e.dosDate);
    put32(h, e.crc);
    put32(h, e.compressed);
    put32(h, e.size);
    put16(h, quint16(e.name.size()));
    put16(h, 0);
    h.append(e.name);
    return m_file.write(h) == h.size();
}

bool ZipWriter::addFile(const QString &name, const QString &sourcePath,
                        const std::function<void(qint64)> &progress,
                        const std::function<bool()> &keepGoing)
{
    if (!safeName(name))
        return fail(QStringLiteral("Unsafe file name in archive"));
    QFile src(sourcePath);
    if (!src.open(QIODevice::ReadOnly))
        return fail(QStringLiteral("Cannot read a file for the archive"));
    if (src.size() >= 0xffffffffLL || m_file.pos() >= 0xf0000000LL)
        return fail(QStringLiteral("Archive is too large"));
    Entry e;
    e.name = name.toUtf8();
    e.method = 0;
    e.offset = quint32(m_file.pos());
    dosTime(QFileInfo(sourcePath).lastModified(), &e.dosTime, &e.dosDate);
    e.size = e.compressed = quint32(src.size());
    if (!writeHeader(e))
        return fail(QStringLiteral("Write failed"));
    uLong crc = crc32(0L, Z_NULL, 0);
    qint64 done = 0;
    QByteArray buf(1 << 20, Qt::Uninitialized);
    while (!src.atEnd()) {
        if (keepGoing && !keepGoing())
            return fail(QStringLiteral("cancelled"));
        const qint64 n = src.read(buf.data(), buf.size());
        if (n < 0)
            return fail(QStringLiteral("Read failed"));
        if (n == 0)
            break;
        crc = crc32(crc, reinterpret_cast<const Bytef *>(buf.constData()), uInt(n));
        if (m_file.write(buf.constData(), n) != n)
            return fail(QStringLiteral("Write failed"));
        done += n;
        if (progress)
            progress(done);
    }
    if (done != qint64(e.size))
        return fail(QStringLiteral("File changed while archiving"));
    e.crc = quint32(crc);
    // Patch the CRC (offset 14 in the local header) and return to the end.
    const qint64 end = m_file.pos();
    m_file.seek(e.offset + 14);
    QByteArray c;
    put32(c, e.crc);
    m_file.write(c);
    m_file.seek(end);
    m_entries.append(e);
    return true;
}

bool ZipWriter::addBytes(const QString &name, const QByteArray &data, bool deflateIt)
{
    if (!safeName(name))
        return fail(QStringLiteral("Unsafe file name in archive"));
    Entry e;
    e.name = name.toUtf8();
    e.offset = quint32(m_file.pos());
    dosTime(QDateTime::currentDateTime(), &e.dosTime, &e.dosDate);
    e.size = quint32(data.size());
    e.crc = quint32(crc32(crc32(0L, Z_NULL, 0), reinterpret_cast<const Bytef *>(data.constData()),
                          uInt(data.size())));
    QByteArray payload = data;
    e.method = 0;
    if (deflateIt && !data.isEmpty()) {
        z_stream z{};
        if (deflateInit2(&z, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK)
            return fail(QStringLiteral("Compression failed"));
        QByteArray out(qsizetype(deflateBound(&z, uLong(data.size()))), Qt::Uninitialized);
        z.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(data.constData()));
        z.avail_in = uInt(data.size());
        z.next_out = reinterpret_cast<Bytef *>(out.data());
        z.avail_out = uInt(out.size());
        const int rc = ::deflate(&z, Z_FINISH);
        const uLong produced = z.total_out;
        deflateEnd(&z);
        if (rc != Z_STREAM_END)
            return fail(QStringLiteral("Compression failed"));
        out.truncate(qsizetype(produced));
        if (out.size() < data.size()) {
            payload = out;
            e.method = 8;
        }
    }
    e.compressed = quint32(payload.size());
    if (!writeHeader(e) || m_file.write(payload) != payload.size())
        return fail(QStringLiteral("Write failed"));
    m_entries.append(e);
    return true;
}

bool ZipWriter::finish()
{
    if (!m_error.isEmpty())
        return false;
    const quint32 cdStart = quint32(m_file.pos());
    QByteArray cd;
    for (const Entry &e : std::as_const(m_entries)) {
        put32(cd, 0x02014b50);
        put16(cd, 20);
        put16(cd, 20);
        put16(cd, 0x0800);
        put16(cd, e.method);
        put16(cd, e.dosTime);
        put16(cd, e.dosDate);
        put32(cd, e.crc);
        put32(cd, e.compressed);
        put32(cd, e.size);
        put16(cd, quint16(e.name.size()));
        put16(cd, 0);
        put16(cd, 0);
        put16(cd, 0);
        put16(cd, 0);
        put32(cd, 0);
        put32(cd, e.offset);
        cd.append(e.name);
    }
    if (m_entries.size() > 65534)
        return fail(QStringLiteral("Too many files"));
    QByteArray end;
    put32(end, 0x06054b50);
    put16(end, 0);
    put16(end, 0);
    put16(end, quint16(m_entries.size()));
    put16(end, quint16(m_entries.size()));
    put32(end, quint32(cd.size()));
    put32(end, cdStart);
    put16(end, 0);
    if (m_file.write(cd) != cd.size() || m_file.write(end) != end.size())
        return fail(QStringLiteral("Write failed"));
    m_file.flush();
    m_file.close();
    return true;
}

void ZipWriter::abort()
{
    const QString path = m_file.fileName();
    m_file.close();
    if (!path.isEmpty())
        QFile::remove(path);
}

bool ZipReader::open(const QString &path)
{
    m_entries.clear();
    m_file.setFileName(path);
    if (!m_file.open(QIODevice::ReadOnly))
        return false;
    const qint64 tail = std::min<qint64>(m_file.size(), 65557);
    m_file.seek(m_file.size() - tail);
    const QByteArray t = m_file.read(tail);
    const qsizetype eocd = t.lastIndexOf(QByteArray("PK\x05\x06", 4));
    if (eocd < 0 || eocd + 22 > t.size())
        return false;
    const int count = get16(t, eocd + 10);
    const quint32 cdSize = get32(t, eocd + 12);
    const quint32 cdOffset = get32(t, eocd + 16);
    m_file.seek(cdOffset);
    const QByteArray cd = m_file.read(cdSize);
    qsizetype p = 0;
    for (int i = 0; i < count; ++i) {
        if (p + 46 > cd.size() || get32(cd, p) != 0x02014b50)
            return false;
        ZipEntryInfo e;
        e.method = get16(cd, p + 10);
        e.crc = get32(cd, p + 16);
        e.compressedSize = get32(cd, p + 20);
        e.size = get32(cd, p + 24);
        const int nameLen = get16(cd, p + 28);
        const int extraLen = get16(cd, p + 30);
        const int commentLen = get16(cd, p + 32);
        e.localOffset = get32(cd, p + 42);
        e.name = QString::fromUtf8(cd.mid(p + 46, nameLen));
        m_entries.append(e);
        p += 46 + nameLen + extraLen + commentLen;
    }
    return true;
}

bool ZipReader::read(const ZipEntryInfo &entry, QByteArray *out, QString *error)
{
    auto fail = [&](const QString &m) {
        if (error)
            *error = m;
        return false;
    };
    m_file.seek(entry.localOffset);
    const QByteArray h = m_file.read(30);
    if (h.size() < 30 || get32(h, 0) != 0x04034b50)
        return fail(QStringLiteral("bad local header"));
    m_file.seek(entry.localOffset + 30 + get16(h, 26) + get16(h, 28));
    const QByteArray payload = m_file.read(entry.compressedSize);
    if (payload.size() != qsizetype(entry.compressedSize))
        return fail(QStringLiteral("truncated"));
    QByteArray data;
    if (entry.method == 0) {
        data = payload;
    } else if (entry.method == 8) {
        data.resize(qsizetype(entry.size));
        z_stream z{};
        if (inflateInit2(&z, -15) != Z_OK)
            return fail(QStringLiteral("inflate init"));
        z.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(payload.constData()));
        z.avail_in = uInt(payload.size());
        z.next_out = reinterpret_cast<Bytef *>(data.data());
        z.avail_out = uInt(data.size());
        const int rc = ::inflate(&z, Z_FINISH);
        inflateEnd(&z);
        if (rc != Z_STREAM_END)
            return fail(QStringLiteral("inflate failed"));
    } else {
        return fail(QStringLiteral("unsupported method"));
    }
    const quint32 crc = quint32(crc32(crc32(0L, Z_NULL, 0),
                                      reinterpret_cast<const Bytef *>(data.constData()), uInt(data.size())));
    if (data.size() != qsizetype(entry.size) || crc != entry.crc)
        return fail(QStringLiteral("crc mismatch"));
    *out = data;
    return true;
}

QByteArray ZipReader::readByName(const QString &name, bool *ok)
{
    for (const ZipEntryInfo &e : std::as_const(m_entries)) {
        if (e.name == name) {
            QByteArray out;
            const bool good = read(e, &out);
            if (ok)
                *ok = good;
            return out;
        }
    }
    if (ok)
        *ok = false;
    return {};
}

} // namespace panbooru::backend
