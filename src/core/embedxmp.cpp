#include "embedxmp.h"

#include <array>

namespace panbooru::core
{

namespace
{
constexpr char kJpegXmpNamespace[] = "http://ns.adobe.com/xap/1.0/"; // followed by a NUL
constexpr char kJpegExtendedXmp[] = "http://ns.adobe.com/xmp/extension/";
constexpr char kPngXmpKeyword[] = "XML:com.adobe.xmp"; // followed by a NUL
constexpr qsizetype kJpegMaxPayload = 65535 - 2;

quint8 byteAt(const QByteArray &b, qsizetype i)
{
    return quint8(b.at(i));
}

quint32 be32At(const QByteArray &b, qsizetype i)
{
    return (quint32(byteAt(b, i)) << 24) | (quint32(byteAt(b, i + 1)) << 16) |
           (quint32(byteAt(b, i + 2)) << 8) | quint32(byteAt(b, i + 3));
}

QByteArray be32(quint32 n)
{
    QByteArray out(4, '\0');
    out[0] = char(n >> 24);
    out[1] = char(n >> 16);
    out[2] = char(n >> 8);
    out[3] = char(n);
    return out;
}

bool startsWithNul(const QByteArray &b, qsizetype at, qsizetype end, const char *prefix)
{
    const QByteArray p = QByteArray(prefix) + '\0';
    return end - at >= p.size() && b.mid(at, p.size()) == p;
}

// ---- JPEG -----------------------------------------------------------------

struct JpegLayout {
    qsizetype insertAt = -1; ///< After SOI and the leading APP0/APP1 segments.
    qsizetype xmpAt = -1;    ///< The standard XMP segment, from its 0xFF.
    qsizetype xmpSize = 0;
    bool extended = false;
};

/// Walks the segments up to SOS; nullopt when the structure is broken before it.
std::optional<JpegLayout> jpegLayout(const QByteArray &b)
{
    if (b.size() < 4 || byteAt(b, 0) != 0xff || byteAt(b, 1) != 0xd8)
        return std::nullopt;
    JpegLayout out;
    out.insertAt = 2;
    bool leading = true;
    qsizetype pos = 2;
    while (true) {
        if (pos + 2 > b.size() || byteAt(b, pos) != 0xff)
            return std::nullopt;
        qsizetype m = pos + 1;
        while (m < b.size() && byteAt(b, m) == 0xff) // fill bytes
            ++m;
        if (m >= b.size())
            return std::nullopt;
        const quint8 marker = byteAt(b, m);
        if (marker == 0xda || marker == 0xd9) // SOS or EOI: the header is over
            return out;
        if (marker == 0x01 || (marker >= 0xd0 && marker <= 0xd7)) { // no length
            pos = m + 1;
            leading = false;
            continue;
        }
        if (m + 3 > b.size())
            return std::nullopt;
        const qsizetype length = (qsizetype(byteAt(b, m + 1)) << 8) | byteAt(b, m + 2);
        const qsizetype end = m + 1 + length;
        if (length < 2 || end > b.size())
            return std::nullopt;
        const qsizetype payload = m + 3;
        bool isXmp = false;
        if (marker == 0xe1) {
            if (startsWithNul(b, payload, end, kJpegXmpNamespace)) {
                isXmp = true;
                if (out.xmpAt < 0) {
                    out.xmpAt = pos;
                    out.xmpSize = end - pos;
                }
            } else if (startsWithNul(b, payload, end, kJpegExtendedXmp)) {
                out.extended = true;
            }
        }
        if (leading && !isXmp && (marker == 0xe0 || marker == 0xe1))
            out.insertAt = end;
        else
            leading = false;
        pos = end;
    }
}

// ---- PNG ------------------------------------------------------------------

const QByteArray &pngSignature()
{
    static const QByteArray sig("\x89PNG\r\n\x1a\n", 8);
    return sig;
}

struct PngLayout {
    qsizetype afterIhdr = -1;
    qsizetype xmpAt = -1; ///< The XMP iTXt chunk, from its length field.
    qsizetype xmpSize = 0;
};

std::optional<PngLayout> pngLayout(const QByteArray &b)
{
    if (!b.startsWith(pngSignature()))
        return std::nullopt;
    PngLayout out;
    qsizetype pos = pngSignature().size();
    bool first = true;
    while (true) {
        if (pos + 12 > b.size())
            return std::nullopt;
        const quint32 length = be32At(b, pos);
        if (length > quint32(b.size()))
            return std::nullopt;
        const qsizetype end = pos + 12 + qsizetype(length);
        if (end > b.size())
            return std::nullopt;
        const QByteArray type = b.mid(pos + 4, 4);
        if (first) {
            if (type != "IHDR")
                return std::nullopt;
            out.afterIhdr = end;
            first = false;
        }
        if (type == "iTXt" && out.xmpAt < 0 && startsWithNul(b, pos + 8, end - 4, kPngXmpKeyword)) {
            out.xmpAt = pos;
            out.xmpSize = end - pos;
        }
        if (type == "IEND")
            return out;
        pos = end;
    }
}

} // namespace

quint32 crc32(const QByteArray &bytes)
{
    static const std::array<quint32, 256> table = [] {
        std::array<quint32, 256> t{};
        for (quint32 n = 0; n < 256; ++n) {
            quint32 c = n;
            for (int k = 0; k < 8; ++k)
                c = (c & 1) ? 0xedb88320u ^ (c >> 1) : c >> 1;
            t[n] = c;
        }
        return t;
    }();
    quint32 c = 0xffffffffu;
    for (const char ch : bytes)
        c = table[(c ^ quint8(ch)) & 0xff] ^ (c >> 8);
    return c ^ 0xffffffffu;
}

QByteArray xmpPacket(const DownloadedPost &post)
{
    QByteArray xmp = sidecarXmp(post);
    if (xmp.startsWith("<?xml")) {
        const qsizetype end = xmp.indexOf("?>");
        xmp = xmp.mid(end + 2);
    }
    return QByteArray("<?xpacket begin=\"\xef\xbb\xbf\" id=\"W5M0MpCehiHzreSzNTczkc9d\"?>") +
           xmp.trimmed() + "\n<?xpacket end=\"w\"?>";
}

std::optional<QByteArray> embedXmp(const QByteArray &file, const QByteArray &packet)
{
    if (const auto jpeg = jpegLayout(file)) {
        if (jpeg->xmpAt >= 0 || jpeg->extended)
            return std::nullopt;
        const QByteArray payload = QByteArray(kJpegXmpNamespace) + '\0' + packet;
        if (payload.size() > kJpegMaxPayload)
            return std::nullopt;
        const qsizetype length = payload.size() + 2;
        QByteArray seg("\xff\xe1", 2);
        seg += char(length >> 8);
        seg += char(length & 0xff);
        seg += payload;
        QByteArray out = file;
        out.insert(jpeg->insertAt, seg);
        return out;
    }
    if (const auto png = pngLayout(file)) {
        if (png->xmpAt >= 0)
            return std::nullopt;
        // keyword NUL, compression flag 0, method 0, empty language NUL, empty translation NUL.
        const QByteArray data = QByteArray(kPngXmpKeyword) + QByteArray("\0\0\0\0\0", 5) + packet;
        const QByteArray typed = QByteArray("iTXt") + data;
        const QByteArray c = be32(quint32(data.size())) + typed + be32(crc32(typed));
        QByteArray out = file;
        out.insert(png->afterIhdr, c);
        return out;
    }
    return std::nullopt;
}

std::optional<QByteArray> stripXmp(const QByteArray &file)
{
    if (const auto jpeg = jpegLayout(file)) {
        if (jpeg->xmpAt < 0)
            return std::nullopt;
        QByteArray out = file;
        out.remove(jpeg->xmpAt, jpeg->xmpSize);
        return out;
    }
    if (const auto png = pngLayout(file)) {
        if (png->xmpAt < 0)
            return std::nullopt;
        QByteArray out = file;
        out.remove(png->xmpAt, png->xmpSize);
        return out;
    }
    return std::nullopt;
}

} // namespace panbooru::core
