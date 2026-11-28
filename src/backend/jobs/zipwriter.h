#pragma once

#include <QByteArray>
#include <QFile>
#include <QList>
#include <QString>
#include <functional>

namespace panbooru::backend
{

/// Minimal ZIP writer (zlib for CRC32 and deflate). Entries are stored (no compression) when
/// added from files, and deflated when added from memory. No ZIP64: entries and the archive stay
/// under 4 GiB (the export limits are far below). The output must be seekable; local headers
/// are patched with the CRC after the data was streamed, so no data descriptors are used.
class ZipWriter
{
public:
    ~ZipWriter();
    bool open(const QString &path);
    /// Streams `sourcePath` as a stored entry. `progress(bytesWrittenOfThisFile)` is called per
    /// chunk; return false from `keepGoing` to abort (the writer then fails with "cancelled").
    bool addFile(const QString &name, const QString &sourcePath,
                 const std::function<void(qint64)> &progress = {},
                 const std::function<bool()> &keepGoing = {});
    bool addBytes(const QString &name, const QByteArray &data, bool deflate = true);
    /// Writes the central directory. After this the file is a valid archive.
    bool finish();
    void abort(); ///< Closes and deletes the partial file.
    QString error() const { return m_error; }

    /// True for names that are safe inside an archive (no "..", no leading slash or backslash).
    static bool safeName(const QString &name);

private:
    struct Entry {
        QByteArray name;
        quint32 crc = 0;
        quint32 size = 0;
        quint32 compressed = 0;
        quint16 method = 0;
        quint32 offset = 0;
        quint16 dosTime = 0;
        quint16 dosDate = 0;
    };
    bool writeHeader(const Entry &entry);
    bool fail(const QString &message);
    QFile m_file;
    QList<Entry> m_entries;
    QString m_error;
};

/// Reads archives written by `ZipWriter` (and plain stored/deflated ones): for tests and the
/// archive importer.
struct ZipEntryInfo {
    QString name;
    quint16 method = 0;
    quint32 crc = 0;
    quint32 compressedSize = 0;
    quint32 size = 0;
    quint32 localOffset = 0;
};

class ZipReader
{
public:
    bool open(const QString &path);
    const QList<ZipEntryInfo> &entries() const { return m_entries; }
    /// Extracts one entry fully, verifying its CRC32.
    bool read(const ZipEntryInfo &entry, QByteArray *out, QString *error = nullptr);
    QByteArray readByName(const QString &name, bool *ok = nullptr);

private:
    QFile m_file;
    QList<ZipEntryInfo> m_entries;
};

} // namespace panbooru::backend
