#pragma once

#include "backend/secretstore.h"

#include <QList>
#include <functional>
#include <utility>

/// A file store whose boorus' keys (`booru.*`) can be held "being read", with the waits for them
/// kept by the test until `release`.
class HeldSecretStore : public panbooru::backend::FileSecretStore
{
public:
    using FileSecretStore::FileSecretStore;
    bool holding = false;
    /// Reads of boorus' keys failed (a denied keychain prompt): not readable, not pending.
    bool failing = false;
    QList<std::function<void()>> waits;
    bool readable(const QString &key) const override
    {
        return !pending(key) && !(failing && key.startsWith(QLatin1String("booru.")));
    }
    bool pending(const QString &key) const override
    {
        return holding && key.startsWith(QLatin1String("booru."));
    }
    void whenLoaded(const QStringList &, QObject *, std::function<void()> done) override
    {
        if (!holding) {
            done();
            return;
        }
        waits.append(std::move(done));
    }
    void release()
    {
        holding = false;
        const auto all = std::exchange(waits, {});
        for (const auto &w : all)
            w();
    }
};
