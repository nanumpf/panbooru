#include "viewersupport.h"

#include "apibridge.h"
#include "net/apiclient.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QUrl>

using namespace panbooru::core;

namespace
{
QString key(const QString &viewKey, const char *name)
{
    return QStringLiteral("viewer/%1/%2")
        .arg(viewKey.isEmpty() ? QStringLiteral("_") : viewKey, QLatin1String(name));
}
} // namespace

QVariantMap ViewerSupport::tagMeta(const QStringList &names) const
{
    QVariantMap out;
    const auto known = m_cache.read(names);
    for (auto it = known.cbegin(); it != known.cend(); ++it)
        out.insert(it.key(), QVariantMap{{"category", it->category}, {"count", it->count}});
    return out;
}

void ViewerSupport::ensureTags(const QStringList &names)
{
    auto *client = ApiBridge::create(nullptr, nullptr)->client();
    const auto batches = m_cache.planFetch(names);
    for (const QStringList &batch : batches) {
        const QJsonValue json = QJsonValue::fromVariant(QVariantMap{{"names", QVariant(batch)}});
        client->request("POST", QStringLiteral("/api/source/gelbooru/tags"), json, this,
                        [this, batch](const panbooru::net::ApiResult &r) {
                            if (r.ok) {
                                QList<TagRow> rows;
                                const auto tags = r.data.toObject().value("tags").toArray();
                                for (const auto &t : tags) {
                                    const auto o = t.toObject();
                                    rows.append({o.value("name").toString(),
                                                 o.value("category").toString(),
                                                 o.value("count").toDouble()});
                                }
                                m_cache.write(rows);
                            }
                            m_cache.finishBatch(batch);
                            emit tagsChanged();
                        });
    }
}

bool ViewerSupport::panelOpen(const QString &viewKey) const
{
    return QSettings().value(key(viewKey, "panelOpen"), false).toBool();
}

void ViewerSupport::setPanelOpen(const QString &viewKey, bool open)
{
    QSettings().setValue(key(viewKey, "panelOpen"), open);
}

int ViewerSupport::panelWidth(const QString &viewKey) const
{
    return QSettings().value(key(viewKey, "panelWidth"), 310).toInt();
}

void ViewerSupport::setPanelWidth(const QString &viewKey, int width)
{
    QSettings().setValue(key(viewKey, "panelWidth"), width);
}

void ViewerSupport::probeSize(const QString &path, const QJSValue &callback)
{
    auto *client = ApiBridge::create(nullptr, nullptr)->client();
    QNetworkReply *reply = client->network()->head(client->buildRequest(path, 15000));
    QJSValue cb = callback;
    QPointer<ViewerSupport> self(this);
    connect(reply, &QNetworkReply::finished, this, [reply, cb, self]() mutable {
        reply->deleteLater();
        double bytes = -1;
        if (reply->error() == QNetworkReply::NoError) {
            bool ok = false;
            const double v = reply->header(QNetworkRequest::ContentLengthHeader).toDouble(&ok);
            if (ok)
                bytes = v;
        }
        if (self && cb.isCallable())
            cb.call({bytes});
    });
}

void ViewerSupport::warm(const QVariantList &requests)
{
    auto *client = ApiBridge::create(nullptr, nullptr)->client();
    for (const QVariant &entry : requests) {
        const QVariantMap request = entry.toMap();
        const QString url = request.value("url").toString();
        if (url.isEmpty())
            continue;
        QNetworkRequest req = client->buildRequest(url, 60000);
        req.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::PreferCache);
        QNetworkReply *reply = request.value("method").toString() == QLatin1String("HEAD")
                                   ? client->network()->head(req)
                                   : client->network()->get(req);
        connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    }
}

void ViewerSupport::fetchToFile(const QString &path, const QJSValue &callback)
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) +
                        QStringLiteral("/animated");
    QDir().mkpath(dir);
    const QString hash = QString::fromLatin1(
        QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha1).toHex());
    const QString file = dir + QLatin1Char('/') + hash;
    QJSValue cb = callback;
    if (QFile::exists(file)) {
        if (cb.isCallable())
            cb.call({QUrl::fromLocalFile(file).toString()});
        return;
    }
    auto *client = ApiBridge::create(nullptr, nullptr)->client();
    QNetworkReply *reply = client->network()->get(client->buildRequest(path, 120000));
    QPointer<ViewerSupport> self(this);
    connect(reply, &QNetworkReply::finished, this, [reply, cb, self, file]() mutable {
        reply->deleteLater();
        QString url;
        if (reply->error() == QNetworkReply::NoError) {
            QSaveFile out(file);
            if (out.open(QIODevice::WriteOnly) && out.write(reply->readAll()) >= 0 && out.commit())
                url = QUrl::fromLocalFile(file).toString();
        }
        if (self && cb.isCallable())
            cb.call({url});
    });
}
