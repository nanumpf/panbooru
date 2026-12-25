#include "mousenavigation.h"

#include <QKeyEvent>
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

void MouseNavigation::setBackAvailable(bool available)
{
    if (m_backAvailable == available)
        return;
    m_backAvailable = available;
    emit backAvailableChanged();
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
    case QEvent::KeyPress:
    case QEvent::KeyRelease: {
        const auto *key = static_cast<QKeyEvent *>(event);
        if (key->key() != Qt::Key_Back)
            break;
        // Nothing here takes the key: on to the items, or past them.
        const auto pass = [&] {
            if (!m_backToSystem)
                return QObject::eventFilter(watched, event);
            event->ignore();
            return true;
        };
        if (event->type() == QEvent::KeyRelease) {
            // The release belongs to its press: going back may have emptied the history (so
            // `backAvailable` is false now), but Android must not see this Back as unhandled.
            if (!m_backPressConsumed)
                return pass();
            m_backPressConsumed = false;
            return true;
        }
        if (key->isAutoRepeat())
            return m_backPressConsumed || pass();
        if (!m_backAvailable)
            return pass();
        m_backPressConsumed = true;
        emit back();
        return true;
    }
    default:
        break;
    }
    return QObject::eventFilter(watched, event);
}
