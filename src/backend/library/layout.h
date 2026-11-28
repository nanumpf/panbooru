#pragma once

#include <QJsonObject>
#include <QString>
#include <functional>

namespace panbooru::backend
{

/// The `layout` half of every PAGEDATA reply (`{layout: {...}, page: {...}}`). It replaces the
/// SvelteKit root layout load: `{authenticated, removalId, albums, albumSidebar, savedSearches}`.
///
/// Each library service contributes the keys it owns by registering a provider:
///   - items/removals (this folder) provide `removalId`;
///   - collections provide `albums`, `albumSidebar`, `savedSearches`.
/// A provider calls its callback exactly once, synchronously or later (on the GUI thread when it
/// hops through `DbThread::run(..., context, done)`), with an object whose keys are merged into
/// the layout. Providers run in registration order; later keys override earlier ones.
using LayoutFn = std::function<void(std::function<void(QJsonObject)>)>;

/// Registers (or replaces, same `key`) a provider. `owner` lets a service drop its providers in
/// its destructor with `unregisterLayoutProviders(owner)` (tests build many Backends in one
/// process, and a provider usually captures its service).
void registerLayoutProvider(const QString &key, LayoutFn provider, const void *owner = nullptr);
void unregisterLayoutProviders(const void *owner);

/// Runs every provider and calls `done` once with the merged layout. The base object is
/// `{authenticated: true}`. Call from the GUI thread.
void collectLayout(std::function<void(QJsonObject)> done);

} // namespace panbooru::backend
