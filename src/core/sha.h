#pragma once

#include <QByteArray>
#include <QByteArrayView>

namespace panbooru::core
{

/// SHA-256 / SHA-1 of `data`, raw bytes; the same result as `QCryptographicHash::hash`.
/// One hasher per thread is reused: Qt's OpenSSL backend loads and unloads a provider for every
/// one-shot `hash()` call, which costs about 200 times the hashing itself on short inputs.
QByteArray sha256(QByteArrayView data);
QByteArray sha1(QByteArrayView data);

} // namespace panbooru::core
