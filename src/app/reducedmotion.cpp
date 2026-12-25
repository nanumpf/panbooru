#include "reducedmotion.h"

#include <QtGlobal>

namespace panbooru::app
{

#ifdef Q_OS_MACOS
bool platformReducedMotion(); // reducedmotion_mac.mm
#else
static bool platformReducedMotion()
{
    return false;
}
#endif

bool systemReducedMotion()
{
    bool set = false;
    const int value = qEnvironmentVariableIntValue("PANBOORU_REDUCED_MOTION", &set);
    return set ? value != 0 : platformReducedMotion();
}

} // namespace panbooru::app
