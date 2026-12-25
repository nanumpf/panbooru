#pragma once

#include <QtCore/private/qabstractanimation_p.h>

/// While it lives, animations go on by one frame's time (16 ms) at every tick, however late it
/// comes. For tests that count the places a motion is seen at: by the clock, a slow machine shows
/// only one or two. Motion takes longer than its duration there, so only those tests use it.
class SteadyMotion
{
public:
    SteadyMotion() { QUnifiedTimer::instance()->setConsistentTiming(true); }
    ~SteadyMotion() { QUnifiedTimer::instance()->setConsistentTiming(false); }
    Q_DISABLE_COPY_MOVE(SteadyMotion)
};
