#include "keyedlistmodel.h"

#include <QSet>

namespace
{
constexpr int kItemRole = Qt::UserRole + 1;
}

KeyedListModel::KeyedListModel(QObject *parent) : QAbstractListModel(parent) {}

int KeyedListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_items.size());
}

QVariant KeyedListModel::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid) || role != kItemRole)
        return {};
    return m_items[index.row()];
}

QHash<int, QByteArray> KeyedListModel::roleNames() const
{
    return {{kItemRole, "modelData"}};
}

QString KeyedListModel::keyOf(const QVariant &item) const
{
    return item.toMap().value(m_key).toString();
}

void KeyedListModel::setItems(const QVariantList &items)
{
    QVariantList next;
    QSet<QString> keys;
    for (const QVariant &item : items) {
        next << item.toMap(); // may come as a JS object
        keys << keyOf(next.last());
    }
    if (next == m_items)
        return;

    const auto remove = [this](int row) {
        beginRemoveRows({}, row, row);
        m_items.removeAt(row);
        endRemoveRows();
    };
    for (int row = int(m_items.size()) - 1; row >= 0; --row)
        if (!keys.contains(keyOf(m_items[row])))
            remove(row);
    for (int row = 0; row < next.size(); ++row) {
        const QString key = keyOf(next[row]);
        int from = row;
        while (from < m_items.size() && keyOf(m_items[from]) != key)
            ++from;
        if (from >= m_items.size()) {
            beginInsertRows({}, row, row);
            m_items.insert(row, next[row]);
            endInsertRows();
            continue;
        }
        if (from != row) {
            beginMoveRows({}, from, from, {}, row);
            m_items.move(from, row);
            endMoveRows();
        }
        if (m_items[row] != next[row]) {
            m_items[row] = next[row];
            emit dataChanged(index(row), index(row), {kItemRole});
        }
    }
    while (m_items.size() > next.size()) // a key that was there more often
        remove(int(m_items.size()) - 1);
    emit itemsChanged();
}
