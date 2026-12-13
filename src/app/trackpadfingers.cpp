#include "trackpadfingers.h"

#include <QEvent>
#include <QTouchEvent>

TrackpadFingers::~TrackpadFingers()
{
    // Not through setWindow: the window may already be gone (the QPointer null) while the
    // platform side is still attached.
    if (m_window)
        m_window->removeEventFilter(this);
    detach();
}

void TrackpadFingers::setWindow(QWindow *window)
{
    if (window == m_window)
        return;
    if (m_window) {
        m_window->removeEventFilter(this);
        disconnect(m_window, &QObject::destroyed, this, nullptr);
    }
    detach(); // also when the old window was destroyed without telling us
    m_window = window;
    m_lastCentroid = -1;
    m_lastCount = 0;
    if (m_window) {
#if defined(Q_OS_MACOS)
        m_window->installEventFilter(this);
#endif
        connect(m_window, &QObject::destroyed, this, [this] { detach(); });
        attach();
    }
    emit windowChanged();
}

void TrackpadFingers::touches(int count, double centroidX, double widthMm, double timeMs)
{
    // A finger landing or lifting moves the centroid: start again from there instead of
    // counting that as travel.
    if (count == 0 || count != m_lastCount || m_lastCentroid < 0 || widthMm <= 0) {
        m_lastCentroid = count > 0 ? centroidX : -1;
        m_lastCount = count;
        return;
    }
    const double dxMm = (centroidX - m_lastCentroid) * widthMm;
    m_lastCentroid = centroidX;
    if (dxMm != 0)
        emit moved(dxMm, timeMs);
}

bool TrackpadFingers::eventFilter(QObject *watched, QEvent *event)
{
    switch (event->type()) {
    case QEvent::TouchBegin:
    case QEvent::TouchUpdate:
    case QEvent::TouchEnd:
    case QEvent::TouchCancel: {
        const auto *touch = static_cast<QTouchEvent *>(event);
        if (touch->device() && touch->device()->type() == QInputDevice::DeviceType::TouchPad)
            return true; // trackpad touches are ours only; Qt Quick never sees them
        break;
    }
    default:
        break;
    }
    return QObject::eventFilter(watched, event);
}

#if !defined(Q_OS_MACOS)
void TrackpadFingers::attach() {}
void TrackpadFingers::detach() {}
#endif
