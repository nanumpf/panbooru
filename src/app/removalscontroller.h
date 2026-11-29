#pragma once

#include <QJSValue>
#include <QObject>
#include <QQmlEngine>

#include "libraryutil.h"

/// Undo of the last favorite/album removal (the backend keeps one open removal recoverable for
/// 60 s; its id is `layout.removalId` of any page-data reply). Singleton `RemovalsController`.
///
///   RemovalsController.removalId           id of the open removal, "" when none (bindable)
///   RemovalsController.note(id)            remember an id (e.g. from a removal response)
///   RemovalsController.refresh(cb)         ask the backend for the open removal; cb(removalId)
///   RemovalsController.undo(id, cb)        restore it; cb({ok, status, message, ...})
/// `undone()` is emitted after a successful restore; the library models refresh on their own
/// through `Backend::changed`.
class RemovalsController : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(RemovalsController)
    QML_SINGLETON
    Q_PROPERTY(QString removalId READ removalId WRITE note NOTIFY removalIdChanged)

public:
    explicit RemovalsController(QObject *parent = nullptr);
    ~RemovalsController() override;

    /// The one instance (created on first use, also by other C++ controllers).
    static RemovalsController *instance();
    static RemovalsController *create(QQmlEngine *, QJSEngine *);

    QString removalId() const { return m_removalId; }
    /// Records the id from a layout object (`{removalId: string|null}`); other layouts are ignored.
    void noteLayout(const QVariantMap &layout);

    Q_INVOKABLE void note(const QString &id);
    Q_INVOKABLE void refresh(const QJSValue &callback = QJSValue());
    Q_INVOKABLE void undo(const QString &id, const QJSValue &callback = QJSValue());

    void refresh(std::function<void(const QString &)> done);
    void undo(const QString &id, panbooru::app::library::Done done);

signals:
    void removalIdChanged();
    void undone();

private:
    QString m_removalId;
};
