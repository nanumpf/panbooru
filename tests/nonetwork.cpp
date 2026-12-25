// Linked into every test: no test reaches a real server. A host without an override
// (GelbooruFetcher::setTestHostOverride) cannot be looked up, as without a network.
#include "backend/net/gelboorufetcher.h"

#include <QHostAddress>

static const bool offline = [] {
    panbooru::backend::GelbooruFetcher::setTestDefaultResolver(
        [](const QString &) { return QList<QHostAddress>(); });
    return true;
}();
