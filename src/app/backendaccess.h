#pragma once

#include "backend/backend.h"

#include <QJsonValue>
#include <QObject>
#include <functional>
#include <memory>

namespace panbooru::app
{

/// A controller's link to the Backend it works on. There is no process-wide backend: QML
/// singletons get it from their engine's AppContext in `create`, types QML instantiates get it in
/// `componentComplete` (AppContext::of(this)), and tests pass it to the constructor.
/// `backendChanged` is where a controller connects to the new backend's signals.
class BackendClient
{
public:
    virtual ~BackendClient() = default;
    backend::Backend *appBackend() const { return m_backend; }
    void setBackend(backend::Backend *backend)
    {
        if (m_backend == backend)
            return;
        m_backend = backend;
        backendChanged();
    }

protected:
    virtual void backendChanged() {}
    /// The backend's service of type `S`, null without a backend.
    template <class S> S *service() const { return m_backend ? m_backend->service<S>() : nullptr; }

private:
    backend::Backend *m_backend = nullptr;
};

/// Wraps `done` into a service Reply that may be called, copied and dropped on any thread, while
/// `done` itself is only ever run, copied and destroyed on `context`'s thread. Callbacks often
/// hold a QJSValue, and the QML engine's value storage is not thread-safe: copying or freeing one
/// on a DB or network thread corrupts it and crashes the GUI thread later.
backend::Reply replyOn(QObject *context, std::function<void(const backend::Result &)> done);

/// The same for a callback that takes a `T` and is called at most once.
template <class T>
std::function<void(const T &)> callbackOn(QObject *context, std::function<void(const T &)> done)
{
    auto value = std::make_shared<T>();
    const backend::Reply reply = replyOn(
        context, [value, done = std::move(done)](const backend::Result &) { done(*value); });
    return [value, reply](const T &v) {
        *value = v;
        reply({});
    };
}

/// Percent-encodes one path segment (encodeURIComponent).
QString encodeSegment(const QString &value);

} // namespace panbooru::app
