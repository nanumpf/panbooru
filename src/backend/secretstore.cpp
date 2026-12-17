#include "secretstore.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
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

void SecretStore::apply(Change change, QObject *context, std::function<void(bool ok)> done)
{
    const bool ok = change(*this);
    if (done && context)
        QMetaObject::invokeMethod(context, [done = std::move(done), ok] { done(ok); },
                                  Qt::QueuedConnection);
}

void SecretStore::whenLoaded(const QStringList &, QObject *context, std::function<void()> done)
{
    if (done && context)
        QMetaObject::invokeMethod(context, std::move(done), Qt::QueuedConnection);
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
