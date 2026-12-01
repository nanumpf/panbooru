#include "sha.h"

#include <QCryptographicHash>

namespace panbooru::core
{

namespace
{
QByteArray digest(QCryptographicHash &hash, QByteArrayView data)
{
    hash.reset();
    hash.addData(data);
    return hash.result();
}
} // namespace

QByteArray sha256(QByteArrayView data)
{
    thread_local QCryptographicHash hash(QCryptographicHash::Sha256);
    return digest(hash, data);
}

QByteArray sha1(QByteArrayView data)
{
    thread_local QCryptographicHash hash(QCryptographicHash::Sha1);
    return digest(hash, data);
}

} // namespace panbooru::core
