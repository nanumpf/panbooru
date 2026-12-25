#include "imagedroparea.h"
#include "lookupinput.h"

using panbooru::app::LookupInput;

ImageDropArea::ImageDropArea(QQuickItem *parent) : QQuickItem(parent)
{
    setFlag(ItemAcceptsDrops);
}

void ImageDropArea::setActive(bool active)
{
    if (m_active == active)
        return;
    m_active = active;
    emit activeChanged();
}

void ImageDropArea::dragEnterEvent(QDragEnterEvent *event)
{
    // A drag from this app has a source.
    const bool wanted = m_lookup && isEnabled() && !event->source() &&
                        LookupInput::of(event->mimeData()).kind != LookupInput::Kind::None;
    setActive(wanted);
    if (wanted) {
        event->setDropAction(Qt::CopyAction);
        event->accept();
    } else {
        event->ignore();
    }
}

void ImageDropArea::dragMoveEvent(QDragMoveEvent *event)
{
    if (m_active) {
        event->setDropAction(Qt::CopyAction);
        event->accept();
    } else {
        event->ignore();
    }
}

void ImageDropArea::dragLeaveEvent(QDragLeaveEvent *)
{
    setActive(false);
}

void ImageDropArea::dropEvent(QDropEvent *event)
{
    const bool wanted = m_active && m_lookup;
    setActive(false);
    if (wanted && m_lookup->lookUp(event->mimeData())) {
        event->setDropAction(Qt::CopyAction); // the other app keeps its file
        event->accept();
    } else {
        event->ignore();
    }
}

void ImageDropArea::itemChange(ItemChange change, const ItemChangeData &value)
{
    if ((change == ItemEnabledHasChanged || change == ItemVisibleHasChanged) && !value.boolValue)
        setActive(false);
    QQuickItem::itemChange(change, value);
}
