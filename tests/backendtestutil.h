#pragma once

#include "backend/backend.h"

#include <QTemporaryDir>
#include <memory>

/// A Backend over a temp data dir with all installed services. For service tests.
struct TestBackend {
    QTemporaryDir dir;
    std::unique_ptr<panbooru::backend::Backend> backend;
    TestBackend()
    {
        panbooru::backend::DataPaths p{dir.path() + "/data", dir.path() + "/cache"};
        backend = std::make_unique<panbooru::backend::Backend>(p);
        QString err;
        if (!backend->open(&err))
            qFatal("backend open failed: %s", qPrintable(err));
    }
    panbooru::backend::Result call(const QString &method, const QString &path,
                                   const QJsonValue &body = QJsonValue::Undefined)
    {
        return backend->router().call(method, path, body);
    }
};
