#pragma once

#include "imagelookupcontroller.h"

#include <QPointer>
#include <QQuickItem>

/// Takes image and video files and images dragged in from other apps and looks them up. The data
/// is read here (LookupInput), so QML never sees a path. Tiles dragged inside the app are ignored,
/// also with their original files along.
///
///   ImageDropArea { id: zone; lookup: ImageLookup; Rectangle { visible: zone.active } }
class ImageDropArea : public QQuickItem
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ImageLookupController *lookup MEMBER m_lookup NOTIFY lookupChanged)
    /// Something that can be looked up is held over the area.
    Q_PROPERTY(bool active READ active NOTIFY activeChanged)

public:
    explicit ImageDropArea(QQuickItem *parent = nullptr);
    bool active() const { return m_active; }

signals:
    void lookupChanged();
    void activeChanged();

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void itemChange(ItemChange change, const ItemChangeData &value) override;

private:
    void setActive(bool active);
    QPointer<ImageLookupController> m_lookup;
    bool m_active = false;
};
