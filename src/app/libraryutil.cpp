#include "libraryutil.h"

#include "core/postkey.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>
#include <memory>

namespace panbooru::app::library
{

QVariantMap resultMap(const backend::Result &r)
{
    QVariantMap out;
    out.insert(QStringLiteral("ok"), r.ok);
    out.insert(QStringLiteral("data"), r.data.toVariant());
    out.insert(QStringLiteral("code"), r.code);
    out.insert(QStringLiteral("message"), r.message);
    out.insert(QStringLiteral("retryable"), r.retryable);
    for (auto it = r.extra.begin(); it != r.extra.end(); ++it)
        out.insert(it.key(), it.value().toVariant());
    return out;
}

void callJs(QObject *owner, const QJSValue &cb, const QVariantList &args)
{
    if (!cb.isCallable())
        return;
    QJSEngine *engine = qjsEngine(owner);
    if (!engine)
        return;
    QJSValueList list;
    for (const QVariant &arg : args)
        list.append(engine->toScriptValue(arg));
    QJSValue fn = cb;
    const QJSValue result = fn.call(list);
    if (result.isError())
        qWarning().noquote() << "Library callback error:" << result.toString();
}

/// `resultMap` as a JS object. The JSON goes straight into the engine: a page of many posts would
/// otherwise be built once more as QVariants, on the GUI thread.
static QJSValue resultObject(QJSEngine *engine, const backend::Result &r)
{
    QJSValue out = engine->newObject();
    out.setProperty(QStringLiteral("ok"), r.ok);
    out.setProperty(QStringLiteral("data"), engine->toScriptValue(r.data));
    out.setProperty(QStringLiteral("code"), r.code);
    out.setProperty(QStringLiteral("message"), r.message);
    out.setProperty(QStringLiteral("retryable"), r.retryable);
    for (auto it = r.extra.begin(); it != r.extra.end(); ++it)
        out.setProperty(it.key(), engine->toScriptValue(QJsonValue(it.value())));
    return out;
}

Done jsDone(QObject *owner, const QJSValue &cb)
{
    if (!cb.isCallable())
        return [](const backend::Result &) {};
    QPointer<QObject> guard(owner);
    return [guard, cb](const backend::Result &r) {
        QJSEngine *engine = guard ? qjsEngine(guard) : nullptr;
        if (!engine)
            return;
        QJSValue fn = cb;
        const QJSValue result = fn.call({resultObject(engine, r)});
        if (result.isError())
            qWarning().noquote() << "Library callback error:" << result.toString();
    };
}

std::function<void(const backend::Result &)>
joinResults(int count, std::function<void(const QList<backend::Result> &)> done)
{
    auto results = std::make_shared<QList<backend::Result>>();
    return [count, results, done = std::move(done)](const backend::Result &r) {
        results->append(r);
        if (results->size() == count)
            done(*results);
    };
}

namespace
{
QJsonArray stringArray(const QVariant &value)
{
    QJsonArray out;
    for (const QString &s : value.toStringList())
        out.append(s);
    return out;
}

bool isNumber(const QVariant &v)
{
    return v.isValid() && !v.isNull() && v.typeId() != QMetaType::QString
           && v.typeId() != QMetaType::Bool && v.canConvert<double>();
}
} // namespace

QJsonObject dropBody(const QVariantMap &post)
{
    const QString itemId = post.value("itemId").toString();
    const QString mediaRef = post.value("mediaRef").toString();
    const QString id = post.value("id").toString();
    if (!itemId.isEmpty() && mediaRef.isEmpty())
        return {{"itemId", itemId}};
    QString remote = post.value("remoteId").toString();
    if (remote.isEmpty() && !mediaRef.isEmpty())
        remote = id;
    if (remote.isEmpty()) // a library post: its id is the item id
        return {{"itemId", id}};
    QJsonObject body{{"remoteId", remote},
                     {"tags", stringArray(post.value("tags"))},
                     {"width", post.value("width").toDouble()},
                     {"height", post.value("height").toDouble()}};
    if (!mediaRef.isEmpty())
        body.insert("mediaRef", mediaRef);
    if (!post.value("previewRef").toString().isEmpty())
        body.insert("previewRef", post.value("previewRef").toString());
    if (!post.value("rating").toString().isEmpty())
        body.insert("rating", post.value("rating").toString());
    if (isNumber(post.value("score")))
        body.insert("score", post.value("score").toDouble());
    if (isNumber(post.value("postedAt")))
        body.insert("postedAt", post.value("postedAt").toDouble());
    return body;
}

QJsonObject favoriteBody(const QVariantMap &post)
{
    QString key = post.value("remoteId").toString();
    if (key.isEmpty())
        key = core::actedKey(post);
    QJsonObject body{{"remoteId", key},
                     {"tags", stringArray(post.value("tags"))},
                     {"width", post.value("width").toDouble()},
                     {"height", post.value("height").toDouble()}};
    if (!post.value("mediaRef").toString().isEmpty())
        body.insert("mediaRef", post.value("mediaRef").toString());
    if (!post.value("previewRef").toString().isEmpty())
        body.insert("previewRef", post.value("previewRef").toString());
    if (isNumber(post.value("score")))
        body.insert("score", post.value("score").toDouble());
    if (isNumber(post.value("fileSize")))
        body.insert("fileSize", post.value("fileSize").toDouble());
    if (isNumber(post.value("postedAt")))
        body.insert("postedAt", post.value("postedAt").toDouble());
    if (!post.value("rating").toString().isEmpty())
        body.insert("rating", post.value("rating").toString());
    return body;
}

VariantMapListModel::VariantMapListModel(const QByteArrayList &roles, QObject *parent)
    : QAbstractListModel(parent), m_roles(roles)
{
    for (int i = 0; i < roles.size(); ++i)
        m_roleNames.insert(Qt::UserRole + 1 + i, roles.at(i));
}

int VariantMapListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant VariantMapListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size())
        return {};
    const int at = role - Qt::UserRole - 1;
    if (at < 0 || at >= m_roles.size())
        return {};
    return m_rows.at(index.row()).value(QString::fromLatin1(m_roles.at(at)));
}

QVariantMap VariantMapListModel::get(int row) const
{
    return row >= 0 && row < m_rows.size() ? m_rows.at(row) : QVariantMap();
}

int VariantMapListModel::indexOfId(const QString &id) const
{
    for (int i = 0; i < m_rows.size(); ++i)
        if (m_rows.at(i).value(QStringLiteral("id")).toString() == id)
            return i;
    return -1;
}

void VariantMapListModel::setRows(const QVariantList &rows)
{
    QList<QVariantMap> next;
    next.reserve(rows.size());
    for (const QVariant &row : rows)
        next.append(row.toMap());
    bool sameIds = next.size() == m_rows.size();
    for (int i = 0; sameIds && i < next.size(); ++i)
        sameIds = next.at(i).value(QStringLiteral("id")) == m_rows.at(i).value(QStringLiteral("id"));
    if (sameIds) {
        for (int i = 0; i < next.size(); ++i) {
            if (next.at(i) == m_rows.at(i))
                continue;
            m_rows[i] = next.at(i);
            emit dataChanged(index(i), index(i));
        }
        return;
    }
    const int before = int(m_rows.size());
    beginResetModel();
    m_rows = next;
    endResetModel();
    if (before != int(m_rows.size()))
        emit countChanged();
}

} // namespace panbooru::app::library
