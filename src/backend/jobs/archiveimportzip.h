#pragma once

#include <QFile>
#include <QList>
#include <QString>
#include <functional>

namespace panbooru::backend::jobs
{

struct ZipEntry {
    QString name;
    quint16 method = 0; ///< 0 stored, 8 deflate
    quint32 crc = 0;
    quint64 compressedSize = 0;
    quint64 size = 0;
    quint64 localOffset = 0;
    bool directory = false;
};

/// Read-only ZIP access through zlib (stored and deflate entries, ZIP64 sizes and offsets, no
/// encryption). Entries are located through the central directory, so archives written as a
/// stream (data descriptors) read fine. Names are never turned into file paths here.
class ZipReader
{
public:
    bool open(const QString &path, QString *error = nullptr);
    void close() { m_file.close(); }
    const QList<ZipEntry> &entries() const { return m_entries; }
    const ZipEntry *find(const QString &name) const;

    /// A sink gets the decompressed bytes in order; returning false aborts the extraction.
    using Sink = std::function<bool(const char *data, qint64 size)>;
    /// Streams one entry through `sink` and verifies its size and CRC-32. Memory use is bounded
    /// by the chunk size, whatever the entry's size.
    bool extract(const ZipEntry &entry, const Sink &sink, QString *error = nullptr);
    /// Whole entry in memory; fails above `maxBytes`.
    bool readAll(const ZipEntry &entry, QByteArray *out, qint64 maxBytes, QString *error = nullptr);

private:
    bool readCentralDirectory(qint64 offset, qint64 size, quint64 count, QString *error);

    QFile m_file;
    QList<ZipEntry> m_entries;
};

} // namespace panbooru::backend::jobs
