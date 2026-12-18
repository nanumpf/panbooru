#pragma once

#include "offlinenetwork.h"

#include <QObject>
#include <QPointer>

class ApiBridge;
class QQmlEngine;
class WorkspaceController;

namespace panbooru::backend
{
class Backend;
}

namespace panbooru::app
{

/// What the QML side of one app instance works on: the Backend, the `Api` bridge and the
/// workspace state that outlives QML reloads. main.cpp creates it and attaches it to every
/// engine it loads; QML singletons read it in their `create`, instantiated types in
/// `componentComplete`. Nothing here is process-global, so tests build controllers with their
/// own backend instead.
class AppContext : public QObject
{
    Q_OBJECT
public:
    AppContext(backend::Backend *backend, ApiBridge *bridge, QObject *parent = nullptr);
    ~AppContext() override;

    backend::Backend *backend() const { return m_backend; }
    ApiBridge *bridge() const { return m_bridge; }
    /// Created on first use, kept across QML reloads (it holds the open workspace).
    WorkspaceController *workspace();

    /// Makes `context` what `engine` works on, cuts the engine off the network (all traffic
    /// goes through the backend) and installs the `image://booru` icons (BooruIconProvider).
    /// Call it right after creating the engine, before loading QML.
    static void attach(QQmlEngine *engine, AppContext *context);
    static AppContext *of(QQmlEngine *engine);
    /// The context of the engine that created `object` (null outside QML).
    static AppContext *of(const QObject *object);
    /// Shortcut for `of(engine)->backend()`, null when there is none.
    static backend::Backend *backendOf(QQmlEngine *engine);
    static backend::Backend *backendOf(const QObject *object);

private:
    backend::Backend *m_backend;
    ApiBridge *m_bridge;
    WorkspaceController *m_workspace = nullptr;
    OfflineNetworkFactory m_network; ///< Shared by every attached engine; outlives them.
};

} // namespace panbooru::app
