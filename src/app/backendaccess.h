#pragma once

#include "backend/backend.h"

#include <QJsonValue>
#include <QObject>
#include <functional>

namespace panbooru::app
{

/// The one Backend instance of the running app (set in main.cpp before QML loads).
backend::Backend *appBackend();
void setAppBackend(backend::Backend *backend);

/// The running app's service of type `S` (null before the backend is set or if not installed).
template <class S> S *service()
{
    backend::Backend *b = appBackend();
    return b ? b->service<S>() : nullptr;
}

/// Typed controllers talk to services through this (C++ only, never from QML):
///   dispatch(this, "POST", "/api/library/albums", body, [this](const backend::Result &r) {...});
/// `done` always runs on `context`'s thread (the GUI thread for controllers), never synchronously
/// from inside this call, and not at all if `context` was destroyed meanwhile.
void dispatch(QObject *context, const QString &method, const QString &pathAndQuery,
              const QJsonValue &body, std::function<void(const backend::Result &)> done);

/// Wraps `done` into a router reply that may be called, copied and dropped on any thread, while
/// `done` itself is only ever run, copied and destroyed on `context`'s thread. Callbacks often
/// hold a QJSValue, and the QML engine's value storage is not thread-safe: copying or freeing one
/// on a DB or network thread corrupts it and crashes the GUI thread later.
backend::Reply replyOn(QObject *context, std::function<void(const backend::Result &)> done);

/// Percent-encodes one path segment (encodeURIComponent).
QString encodeSegment(const QString &value);

} // namespace panbooru::app
