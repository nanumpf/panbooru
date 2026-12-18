#pragma once

#include "backendaccess.h"

#include <QHash>
#include <QObject>
#include <QQmlEngine>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

namespace panbooru::backend
{
class BooruRegistry;
class BooruSetup;
class SourceService;
} // namespace panbooru::backend

/// The boorus as QML sees them (Settings' Boorus section and the booru menu). Singleton
/// `BoorusController`. Nothing here carries a URL, a host other than the booru's id, a user id or
/// a key: credentials only flow from QML to the backend, and `configured` says whether both are
/// stored.
///
///   boorus        [{id, name, icon, enabled, isDefault, needsKey, configured, removable}], in
///                 Settings order (Gelbooru first). `removable` is false for Gelbooru and the
///                 default.
///   usable        [{id, name, icon}]: the boorus a search may use in the held workspace (a safe
///                 one: Gelbooru only).
///   gelbooruOnly  the held workspace is safe, so it searches Gelbooru only.
///   defaultBooru  the default when usable, else the first usable booru; "" when none is.
///   busy          an `add` from here is running.
///   entry(id)     {id, name, icon}, also for a booru switched off; {} when unknown.
///
/// `icon` is an `image://booru/<id>?r=<revision>` URL (BooruIconProvider; it changes with the
/// icon) or "". `add` emits `added(id)`, or `keyRequired()`
/// when the site wants a key and none was typed (the form then shows the key fields), or
/// `failed(message)` (also at once while busy or without a backend). The other actions emit
/// `failed(message)` when refused; success shows in the lists.
class BoorusController : public QObject, public panbooru::app::BackendClient
{
    Q_OBJECT
    QML_NAMED_ELEMENT(BoorusController)
    QML_SINGLETON
    Q_PROPERTY(QVariantList boorus READ boorus NOTIFY boorusChanged)
    Q_PROPERTY(QVariantList usable READ usable NOTIFY boorusChanged)
    Q_PROPERTY(QString defaultBooru READ defaultBooru NOTIFY boorusChanged)
    Q_PROPERTY(bool gelbooruOnly READ gelbooruOnly NOTIFY boorusChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)

public:
    /// Not default-constructible on purpose: QML must use `create` (which supplies the backend).
    explicit BoorusController(QObject *parent);
    explicit BoorusController(panbooru::backend::Backend *backend, QObject *parent = nullptr);
    /// The engine's backend (AppContext).
    static BoorusController *create(QQmlEngine *engine, QJSEngine *);

    QVariantList boorus() const { return m_boorus; }
    QVariantList usable() const { return m_usable; }
    QString defaultBooru() const { return m_default; }
    bool gelbooruOnly() const { return m_gelbooruOnly; }
    bool busy() const { return m_busy; }

    Q_INVOKABLE void add(const QString &address, const QString &userId, const QString &apiKey);
    Q_INVOKABLE void validate(const QString &id, const QString &userId, const QString &apiKey);
    Q_INVOKABLE void clearCredentials(const QString &id);
    Q_INVOKABLE void setEnabled(const QString &id, bool on);
    Q_INVOKABLE void setDefault(const QString &id);
    Q_INVOKABLE void remove(const QString &id);
    Q_INVOKABLE QVariantMap entry(const QString &id) const;

signals:
    void boorusChanged();
    void busyChanged();
    void added(const QString &id);
    void keyRequired();
    void failed(const QString &message);

protected:
    void backendChanged() override;

private:
    /// Rebuilds the lists from the registry; emits `boorusChanged` when they differ.
    void refresh();
    /// Calls back with failures as `failed`.
    panbooru::backend::Reply reportFailure();
    panbooru::backend::BooruRegistry *registry() const;

    QVariantList m_boorus;
    QVariantList m_usable;
    QString m_default;
    bool m_gelbooruOnly = false;
    QHash<QString, QVariantMap> m_entries; ///< {id, name, icon} by id
    bool m_busy = false;
    QList<QMetaObject::Connection> m_connections;
};
