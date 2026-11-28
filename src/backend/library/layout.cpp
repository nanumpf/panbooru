#include "layout.h"

#include <QMutex>
#include <QMutexLocker>
#include <algorithm>
#include <memory>
#include <vector>

namespace panbooru::backend
{
namespace
{
struct Entry {
    QString key;
    LayoutFn fn;
    const void *owner;
};

QMutex &mutex()
{
    static QMutex m;
    return m;
}

std::vector<Entry> &entries()
{
    static std::vector<Entry> list;
    return list;
}
} // namespace

void registerLayoutProvider(const QString &key, LayoutFn provider, const void *owner)
{
    QMutexLocker lock(&mutex());
    for (Entry &e : entries()) {
        if (e.key == key) {
            e.fn = std::move(provider);
            e.owner = owner;
            return;
        }
    }
    entries().push_back({key, std::move(provider), owner});
}

void unregisterLayoutProviders(const void *owner)
{
    QMutexLocker lock(&mutex());
    auto &list = entries();
    list.erase(std::remove_if(list.begin(), list.end(),
                              [owner](const Entry &e) { return e.owner == owner; }),
               list.end());
}

void collectLayout(std::function<void(QJsonObject)> done)
{
    std::vector<LayoutFn> providers;
    {
        QMutexLocker lock(&mutex());
        for (const Entry &e : entries())
            providers.push_back(e.fn);
    }
    struct State {
        std::vector<QJsonObject> parts;
        int pending = 0;
        std::function<void(QJsonObject)> done;
    };
    auto state = std::make_shared<State>();
    state->parts.resize(providers.size());
    state->pending = int(providers.size());
    state->done = std::move(done);
    auto finish = [state] {
        QJsonObject layout{{QStringLiteral("authenticated"), true}};
        for (const QJsonObject &part : state->parts)
            for (auto it = part.begin(); it != part.end(); ++it)
                layout.insert(it.key(), it.value());
        state->done(layout);
    };
    if (providers.empty()) {
        finish();
        return;
    }
    for (size_t i = 0; i < providers.size(); ++i) {
        auto called = std::make_shared<bool>(false);
        providers[i]([state, i, finish, called](QJsonObject part) {
            if (*called)
                return;
            *called = true;
            state->parts[i] = std::move(part);
            if (--state->pending == 0)
                finish();
        });
    }
}

} // namespace panbooru::backend
