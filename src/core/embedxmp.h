#pragma once

#include "core/sidecars.h"

#include <QByteArray>
#include <QIODevice>
#include <optional>

namespace panbooru::core
{

/// The XMP of `sidecarXmp` as a packet to embed: no XML declaration, wrapped in `<?xpacket?>`.
QByteArray xmpPacket(const DownloadedPost &post);

/// `file` with `packet` inserted as one block and nothing else changed:
/// - JPEG: an APP1 segment after the leading APP0/APP1 segments;
/// - PNG: an `iTXt` chunk after the IHDR;
/// - GIF89a: an `XMP DataXMP` application extension (with its 258-byte trailer) after the global
///   color table;
/// - MP4 (ISO BMFF starting with `ftyp`): an XMP `uuid` box appended at the end, so no offset in
///   the file moves.
/// nullopt for any other format (GIF87a included), a malformed file, a file that already carries
/// XMP, or a packet too large for one JPEG segment. `stripXmp` of the result is `file` again,
/// byte for byte.
std::optional<QByteArray> embedXmp(const QByteArray &file, const QByteArray &packet);

/// `file` without its XMP block (the first one, for an MP4 only a trailing `uuid` box); nullopt
/// when it has none or is not a well-formed file of those formats.
std::optional<QByteArray> stripXmp(const QByteArray &file);

/// For an MP4 on a device, reading box headers only: the XMP `uuid` box to append, or nullopt as
/// `embedXmp` would refuse.
std::optional<QByteArray> mp4XmpBox(QIODevice &file, const QByteArray &packet);
/// The length of an MP4 without its trailing XMP `uuid` box; nullopt when it does not end in one.
std::optional<qint64> mp4WithoutXmp(QIODevice &file);
/// The file starts like an MP4 (`ftyp` box first).
bool looksLikeMp4(const QByteArray &head);

/// CRC-32 (ISO-HDLC, as PNG and zlib use it).
quint32 crc32(const QByteArray &bytes);

} // namespace panbooru::core
