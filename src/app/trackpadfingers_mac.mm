// macOS side of TrackpadFingers (see trackpadfingers.h). Built with ARC.
#include "trackpadfingers.h"

#include <QDateTime>
#include <QGuiApplication>

#import <AppKit/AppKit.h>

void TrackpadFingers::attach()
{
    // Only a Cocoa window's id is an NSView (offscreen and minimal platforms hand out others).
    if (!m_window || QGuiApplication::platformName() != QLatin1String("cocoa"))
        return;
    NSView *view = (__bridge NSView *)reinterpret_cast<void *>(m_window->winId());
    if (!view)
        return;
    m_previousTouchTypes = view.allowedTouchTypes;
    view.allowedTouchTypes = view.allowedTouchTypes | NSTouchTypeMaskIndirect;
    m_view = (__bridge_retained void *)view;
    TrackpadFingers *owner = this;
    id monitor = [NSEvent
        addLocalMonitorForEventsMatchingMask:NSEventMaskGesture
                                     handler:^NSEvent *(NSEvent *event) {
                                         NSView *own = (__bridge NSView *)owner->m_view;
                                         // The view's window may not have existed at attach time.
                                         if (!own || event.window == nil || event.window != own.window)
                                             return event;
                                         NSSet<NSTouch *> *fingers =
                                             [event touchesMatchingPhase:NSTouchPhaseTouching inView:nil];
                                         double sum = 0;
                                         double widthMm = 0;
                                         for (NSTouch *finger in fingers) {
                                             sum += finger.normalizedPosition.x;
                                             widthMm = finger.deviceSize.width * 25.4 / 72.0; // points
                                         }
                                         const int count = int(fingers.count);
                                         owner->touches(count, count > 0 ? sum / count : 0, widthMm,
                                                       double(QDateTime::currentMSecsSinceEpoch()));
                                         return event;
                                     }];
    m_monitor = (__bridge_retained void *)monitor;
}

void TrackpadFingers::detach()
{
    if (m_monitor) {
        id monitor = (__bridge_transfer id)m_monitor;
        m_monitor = nullptr;
        [NSEvent removeMonitor:monitor];
    }
    if (m_view) {
        NSView *view = (__bridge_transfer NSView *)m_view;
        m_view = nullptr;
        view.allowedTouchTypes = NSTouchTypeMask(m_previousTouchTypes);
    }
}
