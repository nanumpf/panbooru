#pragma once

// A tiny ZIP writer for tests (stored and deflate entries), independent of the reader under test.

#include <QByteArray>
#include <QList>
#include <QString>
#include <QtEndian>

#include <zlib.h>

class ZipBuilder
{
public:
    void add(const QString &name, const QByteArray &bytes, bool deflated = false)
    {
        Entry e;
        e.name = name.toUtf8();
        e.crc = quint32(crc32(crc32(0L, Z_NULL, 0), reinterpret_cast<const Bytef *>(bytes.constData()), uInt(bytes.size())));
        e.usize = quint32(bytes.size());
        QByteArray payload = bytes;
        e.method = 0;
        if (deflated) {
            z_stream z{};
            deflateInit2(&z, 6, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
            payload.resize(int(deflateBound(&z, uLong(bytes.size()))) + 16);
            z.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(bytes.constData()));
            z.avail_in = uInt(bytes.size());
            z.next_out = reinterpret_cast<Bytef *>(payload.data());
            z.avail_out = uInt(payload.size());
            deflate(&z, Z_FINISH);
            payload.resize(int(z.total_out));
            deflateEnd(&z);
            e.method = 8;
        }
        e.csize = quint32(payload.size());
        e.offset = quint32(m_data.size());
        put32(0x04034b50);
        put16(20);
        put16(0x0800); // UTF-8 names
        put16(e.method);
        put16(0);
        put16(0x21); // 1980-01-01
        put32(e.crc);
        put32(e.csize);
        put32(e.usize);
        put16(quint16(e.name.size()));
        put16(0);
        m_data += e.name;
        m_data += payload;
        m_entries.append(e);
    }

    QByteArray finish()
    {
        QByteArray out = m_data;
        const quint32 cdStart = quint32(out.size());
        m_data = out;
        for (const Entry &e : m_entries) {
            put32(0x02014b50);
            put16(20);
            put16(20);
            put16(0x0800);
            put16(e.method);
            put16(0);
            put16(0x21);
            put32(e.crc);
            put32(e.csize);
            put32(e.usize);
            put16(quint16(e.name.size()));
            put16(0);
            put16(0);
            put16(0);
            put16(0);
            put32(0);
            put32(e.offset);
            m_data += e.name;
        }
        const quint32 cdSize = quint32(m_data.size()) - cdStart;
        put32(0x06054b50);
        put16(0);
        put16(0);
        put16(quint16(m_entries.size()));
        put16(quint16(m_entries.size()));
        put32(cdSize);
        put32(cdStart);
        put16(0);
        return m_data;
    }

private:
    struct Entry {
        QByteArray name;
        quint32 crc = 0;
        quint32 csize = 0;
        quint32 usize = 0;
        quint32 offset = 0;
        quint16 method = 0;
    };
    void put16(quint16 v)
    {
        char b[2];
        qToLittleEndian(v, b);
        m_data.append(b, 2);
    }
    void put32(quint32 v)
    {
        char b[4];
        qToLittleEndian(v, b);
        m_data.append(b, 4);
    }
    QByteArray m_data;
    QList<Entry> m_entries;
};
