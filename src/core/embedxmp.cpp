#include "embedxmp.h"

#include <QBuffer>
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

// ---- GIF ------------------------------------------------------------------

const QByteArray &gifXmpIntro()
{
    static const QByteArray intro("\x21\xff\x0bXMP DataXMP", 14);
    return intro;
}

/// The XMP spec's magic trailer: read as sub-blocks, the packet and this end in a terminator.
const QByteArray &gifXmpTrailer()
{
    static const QByteArray trailer = [] {
        QByteArray t(1, '\x01');
        for (int v = 0xff; v >= 0; --v)
            t += char(v);
        t += '\0';
        return t;
    }();
    return trailer;
}

struct GifLayout {
    qsizetype insertAt = -1; ///< After the logical screen descriptor and global color table.
    qsizetype xmpAt = -1;
    qsizetype xmpSize = 0;
    bool gif89 = false;
};

/// The end of the sub-blocks starting at `pos` (after their terminator); -1 when cut short.
qsizetype skipSubBlocks(const QByteArray &b, qsizetype pos)
{
    while (true) {
        if (pos >= b.size())
            return -1;
        const quint8 n = byteAt(b, pos);
        ++pos;
        if (n == 0)
            return pos;
        pos += n;
    }
}

qsizetype colorTableSize(quint8 packed)
{
    return (packed & 0x80) ? 3 * (qsizetype(1) << ((packed & 0x07) + 1)) : 0;
}

std::optional<GifLayout> gifLayout(const QByteArray &b)
{
    const bool gif89 = b.startsWith("GIF89a");
    if (!gif89 && !b.startsWith("GIF87a"))
        return std::nullopt;
    if (b.size() < 13)
        return std::nullopt;
    GifLayout out;
    out.gif89 = gif89;
    qsizetype pos = 13 + colorTableSize(byteAt(b, 10));
    out.insertAt = pos;
    while (true) {
        if (pos >= b.size())
            return std::nullopt;
        const quint8 introducer = byteAt(b, pos);
        if (introducer == 0x3b) // trailer
            return out;
        qsizetype end = -1;
        if (introducer == 0x21) {
            end = skipSubBlocks(b, pos + 2);
            if (end > 0 && out.xmpAt < 0 && b.mid(pos, gifXmpIntro().size()) == gifXmpIntro()) {
                out.xmpAt = pos;
                out.xmpSize = end - pos;
            }
        } else if (introducer == 0x2c) {
            if (pos + 10 > b.size())
                return std::nullopt;
            // Descriptor, local color table, LZW minimum code size, then the data sub-blocks.
            end = skipSubBlocks(b, pos + 10 + colorTableSize(byteAt(b, pos + 9)) + 1);
        }
        if (end < 0)
            return std::nullopt;
        pos = end;
    }
}

// ---- MP4 ------------------------------------------------------------------

const QByteArray &mp4XmpUuid()
{
    static const QByteArray uuid("\xbe\x7a\xcf\xcb\x97\xa9\x42\xe8\x9c\x71\x99\x94\x91\xe3\xaf\xac", 16);
    return uuid;
}

struct Mp4Box {
    qint64 at = 0;
    qint64 size = 0;
    qint64 header = 8;
    QByteArray type;
    bool toEnd = false; ///< Size 0: the box runs to the end of its parent.
};

/// The boxes in [from, to); nullopt when one does not fit.
std::optional<QList<Mp4Box>> mp4Boxes(QIODevice &d, qint64 from, qint64 to)
{
    QList<Mp4Box> out;
    qint64 pos = from;
    while (pos < to) {
        if (to - pos < 8 || !d.seek(pos))
            return std::nullopt;
        const QByteArray head = d.read(16);
        if (head.size() < 8)
            return std::nullopt;
        Mp4Box box;
        box.at = pos;
        box.type = head.mid(4, 4);
        const quint32 size32 = be32At(head, 0);
        if (size32 == 1) {
            if (head.size() < 16)
                return std::nullopt;
            box.size = qint64((quint64(be32At(head, 8)) << 32) | be32At(head, 12));
            box.header = 16;
        } else if (size32 == 0) {
            box.size = to - pos;
            box.toEnd = true;
        } else {
            box.size = size32;
        }
        if (box.size < box.header || box.size > to - pos)
            return std::nullopt;
        out.append(box);
        pos += box.size;
    }
    return out;
}

bool isXmpUuid(QIODevice &d, const Mp4Box &box)
{
    return box.type == "uuid" && box.size >= box.header + 16 && d.seek(box.at + box.header) &&
           d.read(16) == mp4XmpUuid();
}

/// Top-level boxes of a well-formed MP4 (`ftyp` first); nullopt otherwise.
std::optional<QList<Mp4Box>> mp4TopLevel(QIODevice &d)
{
    if (!d.seek(0) || !looksLikeMp4(d.peek(8)))
        return std::nullopt;
    return mp4Boxes(d, 0, d.size());
}

/// Any XMP in the file: a top-level XMP `uuid` box or `moov/udta/XMP_`.
std::optional<bool> mp4HasXmp(QIODevice &d, const QList<Mp4Box> &top)
{
    for (const Mp4Box &box : top) {
        if (isXmpUuid(d, box))
            return true;
        if (box.type != "moov")
            continue;
        const auto children = mp4Boxes(d, box.at + box.header, box.at + box.size);
        if (!children)
            return std::nullopt;
        for (const Mp4Box &child : *children) {
            if (child.type != "udta")
                continue;
            const auto data = mp4Boxes(d, child.at + child.header, child.at + child.size);
            if (!data)
                return std::nullopt;
            for (const Mp4Box &entry : *data)
                if (entry.type == "XMP_")
                    return true;
        }
    }
    return false;
}

std::optional<GifLayout> asGif(const QByteArray &b)
{
    return b.startsWith("GIF8") ? gifLayout(b) : std::nullopt;
}

} // namespace

bool looksLikeMp4(const QByteArray &head)
{
    return head.size() >= 8 && head.mid(4, 4) == "ftyp";
}

std::optional<QByteArray> mp4XmpBox(QIODevice &file, const QByteArray &packet)
{
    const auto top = mp4TopLevel(file);
    if (!top || top->isEmpty() || top->first().type != "ftyp" || top->last().toEnd)
        return std::nullopt;
    const auto has = mp4HasXmp(file, *top);
    if (!has || *has)
        return std::nullopt;
    const qint64 size = 8 + mp4XmpUuid().size() + packet.size();
    if (size > 0xffffffffLL)
        return std::nullopt;
    return be32(quint32(size)) + QByteArray("uuid") + mp4XmpUuid() + packet;
}

std::optional<qint64> mp4WithoutXmp(QIODevice &file)
{
    const auto top = mp4TopLevel(file);
    if (!top || top->size() < 2 || !isXmpUuid(file, top->last()))
        return std::nullopt;
    return top->last().at;
}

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
    if (const auto gif = asGif(file)) {
        if (!gif->gif89 || gif->xmpAt >= 0)
            return std::nullopt;
        QByteArray out = file;
        out.insert(gif->insertAt, gifXmpIntro() + packet + gifXmpTrailer());
        return out;
    }
    if (looksLikeMp4(file)) {
        QBuffer buffer(const_cast<QByteArray *>(&file));
        if (!buffer.open(QIODevice::ReadOnly))
            return std::nullopt;
        const auto box = mp4XmpBox(buffer, packet);
        if (!box)
            return std::nullopt;
        return file + *box;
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
    if (const auto gif = asGif(file)) {
        if (gif->xmpAt < 0)
            return std::nullopt;
        QByteArray out = file;
        out.remove(gif->xmpAt, gif->xmpSize);
        return out;
    }
    if (looksLikeMp4(file)) {
        QBuffer buffer(const_cast<QByteArray *>(&file));
        if (!buffer.open(QIODevice::ReadOnly))
            return std::nullopt;
        if (const auto length = mp4WithoutXmp(buffer))
            return file.left(*length);
    }
    return std::nullopt;
}

} // namespace panbooru::core
