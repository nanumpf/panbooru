#include "mousenavigation.h"

#include <QMouseEvent>

void MouseNavigation::setWindow(QQuickWindow *window)
{
    if (m_window == window)
        return;
    if (m_window)
        m_window->removeEventFilter(this);
    m_window = window;
    if (m_window)
        m_window->installEventFilter(this);
    emit windowChanged();
}

void MouseNavigation::setEnabled(bool enabled)
{
    if (m_enabled == enabled)
        return;
    m_enabled = enabled;
    emit enabledChanged();
}

bool MouseNavigation::eventFilter(QObject *watched, QEvent *event)
{
    if (watched != m_window || !m_enabled)
        return QObject::eventFilter(watched, event);
    switch (event->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
    case QEvent::MouseButtonRelease: {
        const auto button = static_cast<QMouseEvent *>(event)->button();
        if (button != Qt::BackButton && button != Qt::ForwardButton)
            break;
        // Act on the press (as browsers do); swallow the rest of the click.
        if (event->type() == QEvent::MouseButtonPress) {
            if (button == Qt::BackButton)
                emit back();
            else
                emit forward();
        }
        return true;
    }
    default:
        break;
    }
    return QObject::eventFilter(watched, event);
}
