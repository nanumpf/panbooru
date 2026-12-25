#pragma once

#include "backend/backend.h"
#include "backend/source/booruregistry.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QTemporaryDir>
#include <memory>
#include <utility>

/// Runs `start(reply)` and spins the event loop until the reply arrives (at most `timeoutMs`;
/// then the result is a TIMEOUT failure).
template <class Start>
panbooru::backend::Result awaitReply(Start &&start, int timeoutMs = 10000)
{
    using panbooru::backend::Result;
    auto out = std::make_shared<Result>(Result::error("TIMEOUT", "Timed out"));
    auto done = std::make_shared<bool>(false);
    start(panbooru::backend::Reply([out, done](const Result &r) {
        *out = r;
        *done = true;
    }));
    QDeadlineTimer deadline(timeoutMs);
    while (!*done && !deadline.hasExpired())
        QCoreApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 5);
    return *out;
}

/// Calls `(service->*method)(args..., reply)` on `backend`'s service of type S and waits for it.
template <class S, class... P, class... A>
panbooru::backend::Result runOn(panbooru::backend::Backend &backend, void (S::*method)(P...),
                                A &&...args)
{
    S *service = backend.service<S>();
    if (!service)
        qFatal("service not installed");
    return awaitReply([&](panbooru::backend::Reply reply) {
        (service->*method)(std::forward<A>(args)..., std::move(reply));
    });
}

/// Spins the event loop until the booru registry has loaded (and set the fetcher's
/// destinations), so a test's own `setDestinations` is not overwritten by it afterwards.
inline void waitForBoorus(panbooru::backend::Backend &backend)
{
    auto *registry = backend.service<panbooru::backend::BooruRegistry>();
    if (!registry)
        return;
    bool loaded = false;
    registry->whenLoaded([&loaded] { loaded = true; });
    QDeadlineTimer deadline(10000);
    while (!loaded && !deadline.hasExpired())
        QCoreApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 5);
    if (!loaded)
        qFatal("booru registry did not load");
}

/// Waits until lookups asked for before have read what they need from the database (some read a few
/// times in a row) and are queued or sent.
inline void waitForReads(panbooru::backend::Backend &backend)
{
    for (int i = 0; i < 6; ++i) {
        bool done = false;
        backend.db().read([](QSqlDatabase &) {}, qApp, [&done] { done = true; });
        QDeadlineTimer deadline(10000);
        while (!done && !deadline.hasExpired())
            QCoreApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 5);
        if (!done)
            qFatal("the database did not answer");
    }
}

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
        waitForBoorus(*backend);
    }
    template <class S, class... P, class... A>
    panbooru::backend::Result run(void (S::*method)(P...), A &&...args)
    {
        return runOn(*backend, method, std::forward<A>(args)...);
    }
    template <class S> S *svc() const { return backend->service<S>(); }
};
