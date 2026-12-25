// The display stays on while a slideshow plays, and only then.

#include "displaywake.h"

#include <QtTest>

#ifdef Q_OS_MACOS
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/pwr_mgt/IOPMLib.h>
#include <unistd.h>
#endif

using panbooru::app::DisplayWake;

#ifdef Q_OS_MACOS
namespace
{
/// How many assertions against display sleep this process holds, as the system sees it.
int assertions()
{
    CFDictionaryRef all = nullptr;
    if (IOPMCopyAssertionsByProcess(&all) != kIOReturnSuccess || !all)
        return -1;
    const int pid = getpid();
    CFNumberRef key = CFNumberCreate(nullptr, kCFNumberIntType, &pid);
    int count = 0;
    if (auto own = static_cast<CFArrayRef>(CFDictionaryGetValue(all, key))) {
        for (CFIndex i = 0; i < CFArrayGetCount(own); ++i) {
            auto entry = static_cast<CFDictionaryRef>(CFArrayGetValueAtIndex(own, i));
            auto type =
                static_cast<CFStringRef>(CFDictionaryGetValue(entry, kIOPMAssertionTypeKey));
            count += type && CFEqual(type, kIOPMAssertionTypePreventUserIdleDisplaySleep);
        }
    }
    CFRelease(key);
    CFRelease(all);
    return count;
}
} // namespace
#endif

class TstDisplayWake : public QObject
{
    Q_OBJECT
private slots:
    void remembersItsState()
    {
        DisplayWake wake;
        QVERIFY(!wake.on());
        wake.set(true);
        QVERIFY(wake.on());
        wake.set(false);
        QVERIFY(!wake.on());
    }

    void holdsAndReleasesTheDisplay()
    {
#ifdef Q_OS_MACOS
        if (assertions() < 0)
            QSKIP("no power management here");
        QCOMPARE(assertions(), 0);
        {
            DisplayWake wake;
            wake.set(true);
            wake.set(true);
            QTRY_COMPARE(assertions(), 1);
            wake.set(false);
            QTRY_COMPARE(assertions(), 0);
            wake.set(true);
            QTRY_COMPARE(assertions(), 1);
        }
        QTRY_COMPARE(assertions(), 0);
#else
        QSKIP("only macOS tells what a process holds");
#endif
    }
};

QTEST_GUILESS_MAIN(TstDisplayWake)
#include "tst_displaywake.moc"
