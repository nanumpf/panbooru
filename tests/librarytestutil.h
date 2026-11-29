#pragma once

#include <QtTest>

#include "backendaccess.h"
#include "backendtestutil.h"
#include "svccall.h"

#include <QJsonArray>
#include <QJsonObject>
#include <memory>

/// Result of an async controller call, waited for with `QTRY_VERIFY(w.done)`.
struct Waiter {
    std::shared_ptr<bool> flag = std::make_shared<bool>(false);
    std::shared_ptr<panbooru::backend::Result> result = std::make_shared<panbooru::backend::Result>();
    bool done() const { return *flag; }
    panbooru::backend::Result get() const { return *result; }
    std::function<void(const panbooru::backend::Result &)> cb() const
    {
        auto f = flag;
        auto r = result;
        return [f, r](const panbooru::backend::Result &x) {
            *r = x;
            *f = true;
        };
    }
};

/// Runs `start(cb)` and waits for the reply (spins the event loop).
template <typename Start>
panbooru::backend::Result await(Start start)
{
    Waiter w;
    start(w.cb());
    const auto flag = w.flag;
    for (int i = 0; i < 400 && !*flag; ++i)
        QTest::qWait(10);
    return w.get();
}

/// A favorited library item (fake source URL; the original download stays queued). Returns its id.
inline QString makeItem(TestBackend &tb, const QString &remoteId, const QString &file)
{
    const QJsonObject post{{"remoteId", remoteId},
                           {"tags", QJsonArray{"solo", "1girl"}},
                           {"width", 800},
                           {"height", 600},
                           {"rating", "general"},
                           {"score", 5},
                           {"fileUrl", "https://img4.gelbooru.com/images/aa/bb/" + file + "?x=1"}};
    return svc::addFavorite(svc::be(tb), post).data.toObject().value("itemId").toString();
}
