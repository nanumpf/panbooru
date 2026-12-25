#include "appcontext.h"
#include "booruiconprovider.h"
#include "lookupimageprovider.h"

#include "workspacecontroller.h"

#include <QQmlEngine>

namespace panbooru::app
{
namespace
{
constexpr const char *kProperty = "panbooruAppContext";
}

AppContext::AppContext(backend::Backend *backend, ApiBridge *bridge, QObject *parent)
    : QObject(parent), m_backend(backend), m_bridge(bridge)
{
}

AppContext::~AppContext()
{
    delete m_workspace;
}

WorkspaceController *AppContext::workspace()
{
    if (!m_workspace)
        m_workspace = new WorkspaceController(m_backend);
    return m_workspace;
}

void AppContext::attach(QQmlEngine *engine, AppContext *context)
{
    engine->setProperty(kProperty, QVariant::fromValue<QObject *>(context));
    engine->setNetworkAccessManagerFactory(&context->m_network);
    // The booru icons (`image://booru/<id>`); the engine owns the provider.
    engine->addImageProvider(QStringLiteral("booru"), new BooruIconProvider(context->backend()));
    // The picture of a running image lookup (`image://lookup/<n>`).
    engine->addImageProvider(QStringLiteral("lookup"), new LookupImageProvider(context->backend()));
}

AppContext *AppContext::of(QQmlEngine *engine)
{
    return engine ? qobject_cast<AppContext *>(engine->property(kProperty).value<QObject *>()) : nullptr;
}

AppContext *AppContext::of(const QObject *object)
{
    return of(object ? qmlEngine(object) : nullptr);
}

backend::Backend *AppContext::backendOf(QQmlEngine *engine)
{
    AppContext *c = of(engine);
    return c ? c->backend() : nullptr;
}

backend::Backend *AppContext::backendOf(const QObject *object)
{
    AppContext *c = of(object);
    return c ? c->backend() : nullptr;
}

} // namespace panbooru::app
