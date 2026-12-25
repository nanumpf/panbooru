// macOS side of systemReducedMotion (see reducedmotion.cpp). Built with ARC.

#import <AppKit/AppKit.h>

namespace panbooru::app
{

bool platformReducedMotion();
bool platformReducedMotion()
{
    return NSWorkspace.sharedWorkspace.accessibilityDisplayShouldReduceMotion;
}

} // namespace panbooru::app
