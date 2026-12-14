#include "reducedmotion.h"

#include <QtGlobal>

// macOS: reducedmotion_mac.mm.
#ifndef Q_OS_MACOS
namespace panbooru::app
{

bool systemReducedMotion()
{
    return false;
}

} // namespace panbooru::app
#endif
