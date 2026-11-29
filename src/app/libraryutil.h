#pragma once

#include <QAbstractListModel>
#include <QByteArrayList>
#include <QJSValue>
#include <QJsonObject>
#include <QObject>
#include <QQmlEngine>
#include <QVariantList>
#include <QVariantMap>
#include <functional>

#include "backend/router.h"

namespace panbooru::app::library
{

using Done = std::function<void(const backend::Result &)>;

/// `{ok, status, data, code, message, retryable, requestId, ...extra}` as seen by QML callbacks.
QVariantMap resultMap(const backend::Result &r);

/// Wraps a JS callback as a `Done`: calls `cb(resultMap(r))` on the GUI thread. A callback that is
/// not callable (or `undefined`) yields a no-op.
Done jsDone(QObject *owner, const QJSValue &cb);

/// Calls `cb` with the given arguments if it is callable and `owner` still has a JS engine.
void callJs(QObject *owner, const QJSValue &cb, const QVariantList &args);

/// Returns a function that collects `count` results and then calls `done` with all of them.
/// The caller handles `count == 0` itself.
std::function<void(const backend::Result &)>
joinResults(int count, std::function<void(const QList<backend::Result> &)> done);

/// Body of a post dropped into favorites/albums: `{itemId}` for library posts, else the remote
/// metadata with `remoteId`.
QJsonObject dropBody(const QVariantMap &post);

/// Body for adding a post to favorites (`POST /api/library/favorites`).
QJsonObject favoriteBody(const QVariantMap &post);

/// List model over maps with a fixed set of keys (one role per key). `id` identifies rows: a
/// refresh with the same ids in the same order only emits `dataChanged`.
class VariantMapListModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
public:
    explicit VariantMapListModel(const QByteArrayList &roles, QObject *parent = nullptr);

    int count() const { return int(m_rows.size()); }
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override { return m_roleNames; }

    Q_INVOKABLE QVariantMap get(int row) const;
    Q_INVOKABLE int indexOfId(const QString &id) const;

    void setRows(const QVariantList &rows);

signals:
    void countChanged();

private:
    QByteArrayList m_roles;
    QHash<int, QByteArray> m_roleNames;
    QList<QVariantMap> m_rows;
};

} // namespace panbooru::app::library
