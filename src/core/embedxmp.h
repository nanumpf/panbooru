#pragma once

#include "core/sidecars.h"

#include <QByteArray>
#include <optional>

namespace panbooru::core
{

/// The XMP of `sidecarXmp` as a packet to embed: no XML declaration, wrapped in `<?xpacket?>`.
QByteArray xmpPacket(const DownloadedPost &post);

/// `file` with `packet` inserted as one block and nothing else changed: an APP1 segment after
/// the leading APP0/APP1 segments of a JPEG, an `iTXt` chunk after the IHDR of a PNG. nullopt for
/// any other format, a malformed file, a file that already carries XMP, or a packet too large
/// for one JPEG segment. `stripXmp` of the result is `file` again, byte for byte.
std::optional<QByteArray> embedXmp(const QByteArray &file, const QByteArray &packet);

/// `file` without its standard XMP block (the JPEG APP1 segment or PNG `iTXt` chunk); nullopt
/// when it has none or is not a well-formed JPEG or PNG.
std::optional<QByteArray> stripXmp(const QByteArray &file);

/// CRC-32 (ISO-HDLC, as PNG and zlib use it).
quint32 crc32(const QByteArray &bytes);

} // namespace panbooru::core
