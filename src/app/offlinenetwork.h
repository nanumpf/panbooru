#pragma once

#include <QQmlNetworkAccessManagerFactory>

namespace panbooru::app
{

/// Network access for a QML engine that never reaches the network. All network traffic goes
/// through the backend's SafeFetcher; QML itself only loads from qrc:, file:, data: (decoded in
/// place) and image providers.
/// Anything else it would fetch on its own (an `<img src>` in styled text, a remote `source`)
/// fails at once with ContentAccessDenied instead of bypassing the destination policy.
class OfflineNetworkFactory : public QQmlNetworkAccessManagerFactory
{
public:
    QNetworkAccessManager *create(QObject *parent) override;
};

} // namespace panbooru::app
