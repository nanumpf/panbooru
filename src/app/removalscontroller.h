#pragma once

#include "backendaccess.h"

#include <QJSValue>
#include <QObject>
#include <QTimer>
#include <QQmlEngine>

#include "libraryutil.h"

/// Undo of the last favorite/album removal (the backend keeps one open removal recoverable for
/// 60 s, a backup's time not counted; ItemService::currentRemoval reports it). Singleton
/// `RemovalsController`.
///
///   RemovalsController.removalId           id of the open removal, "" when none (bindable)
///   RemovalsController.note(id)            remember an id (e.g. from a removal response)
///   RemovalsController.refresh(cb)         ask the backend for the open removal; cb(removalId)
///   RemovalsController.undo(id, cb)        restore it; cb({ok, code, message, ...})
/// `undone()` is emitted after a successful restore; the library models refresh on their own
/// through `Backend::changed`.
class RemovalsController : public QObject, public panbooru::app::BackendClient
{
    Q_OBJECT
    QML_NAMED_ELEMENT(RemovalsController)
    QML_SINGLETON
    Q_PROPERTY(QString removalId READ removalId WRITE note NOTIFY removalIdChanged)

public:
    /// Not default-constructible on purpose: QML must use `create` (which supplies the backend).
    explicit RemovalsController(QObject *parent);
    explicit RemovalsController(panbooru::backend::Backend *backend, QObject *parent = nullptr);
    ~RemovalsController() override;

    static RemovalsController *create(QQmlEngine *engine, QJSEngine *);

    QString removalId() const { return m_removalId; }

    Q_INVOKABLE void note(const QString &id);
    Q_INVOKABLE void refresh(const QJSValue &callback = QJSValue());
    Q_INVOKABLE void undo(const QString &id, const QJSValue &callback = QJSValue());

    void refresh(std::function<void(const QString &)> done);
    void undo(const QString &id, panbooru::app::library::Done done);

signals:
    void removalIdChanged();
    void undone();

protected:
    void backendChanged() override;

private:
    QString m_removalId;
    QTimer m_refresh; ///< Coalesces refreshes after library changes.
};
