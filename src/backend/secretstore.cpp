#include "secretstore.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

namespace panbooru::backend
{

static QJsonObject readAll(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(f.readAll()).object();
}

static bool writeAll(const QString &path, const QJsonObject &obj)
{
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    f.write(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    return f.commit();
}

bool FileSecretStore::set(const QString &key, const QString &value)
{
    QJsonObject o = readAll(m_path);
    o.insert(key, value);
    return writeAll(m_path, o);
}

QString FileSecretStore::get(const QString &key) const
{
    return readAll(m_path).value(key).toString();
}

bool FileSecretStore::remove(const QString &key)
{
    QJsonObject o = readAll(m_path);
    o.remove(key);
    return writeAll(m_path, o);
}

} // namespace panbooru::backend
