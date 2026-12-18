#include "offlinenetwork.h"

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>

namespace panbooru::app
{
namespace
{

/// A reply that fails without sending anything.
class DeniedReply : public QNetworkReply
{
public:
    DeniedReply(QNetworkAccessManager::Operation op, const QNetworkRequest &request,
                QObject *parent)
        : QNetworkReply(parent)
    {
        setRequest(request);
        setUrl(request.url());
        setOperation(op);
        open(QIODevice::ReadOnly);
        setError(ContentAccessDenied, QStringLiteral("Network access from QML is disabled"));
        setFinished(true);
        QTimer::singleShot(0, this, [this]() {
            emit errorOccurred(ContentAccessDenied);
            emit finished();
        });
    }

    void abort() override {}
    qint64 bytesAvailable() const override { return 0; }

protected:
    qint64 readData(char *, qint64) override { return -1; }
};

class OfflineManager : public QNetworkAccessManager
{
public:
    using QNetworkAccessManager::QNetworkAccessManager;

protected:
    QNetworkReply *createRequest(Operation op, const QNetworkRequest &request,
                                 QIODevice *outgoingData) override
    {
        const QString scheme = request.url().scheme();
        // data: URLs (the booru icons) are decoded in place; nothing is sent.
        if (scheme == QLatin1String("file") || scheme == QLatin1String("qrc") ||
            scheme == QLatin1String("data"))
            return QNetworkAccessManager::createRequest(op, request, outgoingData);
        return new DeniedReply(op, request, this);
    }
};

} // namespace

QNetworkAccessManager *OfflineNetworkFactory::create(QObject *parent)
{
    return new OfflineManager(parent);
}

} // namespace panbooru::app
