#pragma once

#include <QAbstractListModel>
#include <QQmlEngine>
#include <QVariantList>

/// A list of maps as a model that keeps its rows when the list is replaced: an item whose `key`
/// field was there before keeps its row, and a view keeps the row's delegate with its keyboard
/// focus, a pressed button and an open menu. (A plain JS array as the model drops every delegate
/// when anything in it differs.)
///
///   Repeater {
///       model: KeyedListModel { items: Library.sidebarAlbums }
///       delegate: AlbumRow { required property var modelData; label: modelData.name }
///   }
///
/// Role: modelData, the item. Items that changed update theirs in place; new, gone and reordered
/// ones insert, remove and move their row only.
class KeyedListModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QVariantList items READ items WRITE setItems NOTIFY itemsChanged)
    /// The field that identifies an item. Set it once, with the model.
    Q_PROPERTY(QString key MEMBER m_key)

public:
    explicit KeyedListModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QVariantList items() const { return m_items; }
    void setItems(const QVariantList &items);

signals:
    void itemsChanged();

private:
    QString keyOf(const QVariant &item) const;

    QString m_key = QStringLiteral("id");
    QVariantList m_items; ///< always maps
};
