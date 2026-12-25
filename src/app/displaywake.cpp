#include "displaywake.h"

#include <QCoreApplication>
#include <QtGlobal>

#if defined(Q_OS_MACOS)
#include <IOKit/pwr_mgt/IOPMLib.h>
#elif defined(Q_OS_ANDROID)
#include <QJniObject>
#elif defined(Q_OS_LINUX)
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>

#include <optional>
#endif

namespace panbooru::app
{

#if defined(Q_OS_MACOS)

struct DisplayWake::Platform {
    IOPMAssertionID id = kIOPMNullAssertionID;

    static void apply(const std::shared_ptr<Platform> &self, bool on)
    {
        if (!on) {
            if (self->id != kIOPMNullAssertionID)
                IOPMAssertionRelease(self->id);
            self->id = kIOPMNullAssertionID;
        } else if (IOPMAssertionCreateWithName(kIOPMAssertionTypePreventUserIdleDisplaySleep,
                                               kIOPMAssertionLevelOn, CFSTR("Slideshow"),
                                               &self->id) != kIOReturnSuccess) {
            self->id = kIOPMNullAssertionID;
        }
    }
};

#elif defined(Q_OS_ANDROID)

struct DisplayWake::Platform {
    static void apply(const std::shared_ptr<Platform> &, bool on)
    {
        // Window flags may only be changed on Android's own main thread; the calls keep their
        // order.
        QNativeInterface::QAndroidApplication::runOnAndroidMainThread([on] {
            constexpr jint keepScreenOn = 0x80; // WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON
            const QJniObject activity = QNativeInterface::QAndroidApplication::context();
            const QJniObject window =
                activity.callObjectMethod("getWindow", "()Landroid/view/Window;");
            if (window.isValid())
                window.callMethod<void>(on ? "addFlags" : "clearFlags", "(I)V", keepScreenOn);
        });
    }
};

#elif defined(Q_OS_LINUX)

struct DisplayWake::Platform {
    bool wanted = false;
    bool asking = false;
    std::optional<uint> cookie;

    static QDBusMessage call(const char *method)
    {
        const QString name = QStringLiteral("org.freedesktop.ScreenSaver");
        QDBusMessage message = QDBusMessage::createMethodCall(
            name, QStringLiteral("/org/freedesktop/ScreenSaver"), name, QLatin1String(method));
        // Not worth starting a service for.
        message.setAutoStartService(false);
        return message;
    }

    /// The answer may come after the slideshow has stopped, or this object is gone: then the
    /// cookie it brings is given back.
    static void apply(const std::shared_ptr<Platform> &self, bool on)
    {
        self->wanted = on;
        if (self->asking)
            return;
        QDBusConnection bus = QDBusConnection::sessionBus();
        if (!on) {
            if (self->cookie) {
                QDBusMessage message = call("UnInhibit");
                message << *self->cookie;
                bus.send(message);
            }
            self->cookie.reset();
            return;
        }
        if (self->cookie || !bus.isConnected())
            return;
        QDBusMessage message = call("Inhibit");
        message << QStringLiteral("Panbooru") << QStringLiteral("Slideshow");
        self->asking = true;
        auto *watcher =
            new QDBusPendingCallWatcher(bus.asyncCall(message), QCoreApplication::instance());
        QObject::connect(watcher, &QDBusPendingCallWatcher::finished, watcher, [self, watcher] {
            watcher->deleteLater();
            self->asking = false;
            const QDBusPendingReply<uint> reply = *watcher;
            if (reply.isError())
                return;
            self->cookie = reply.value();
            apply(self, self->wanted);
        });
    }
};

#else

struct DisplayWake::Platform {
    static void apply(const std::shared_ptr<Platform> &, bool) {}
};

#endif

DisplayWake::DisplayWake() : m_platform(std::make_shared<Platform>()) {}

DisplayWake::~DisplayWake()
{
    set(false);
}

void DisplayWake::set(bool on)
{
    if (on == m_on)
        return;
    m_on = on;
    Platform::apply(m_platform, on);
}

} // namespace panbooru::app
