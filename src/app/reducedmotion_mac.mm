// macOS side of systemReducedMotion (see reducedmotion.h). Built with ARC.
#include "reducedmotion.h"

#import <AppKit/AppKit.h>

namespace panbooru::app
{

bool systemReducedMotion()
{
    return NSWorkspace.sharedWorkspace.accessibilityDisplayShouldReduceMotion;
}

} // namespace panbooru::app
