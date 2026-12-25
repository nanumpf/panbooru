// macOS side of watchAppHidden (see apphidden.h). Built with ARC.
#include "apphidden.h"

#import <AppKit/AppKit.h>

namespace panbooru::app
{

std::shared_ptr<void> watchAppHidden(std::function<void(bool hidden)> changed)
{
    NSNotificationCenter *center = NSNotificationCenter.defaultCenter;
    const auto observe = [&](NSNotificationName name, bool hidden) -> id {
        // A copy: the block would keep no more than a reference to the parameter.
        const std::function<void(bool)> call = changed;
        return [center addObserverForName:name
                                   object:nil
                                    queue:nil
                               usingBlock:^(NSNotification *) {
                                 call(hidden);
                               }];
    };
    struct Watch {
        id hide, unhide;
        ~Watch()
        {
            [NSNotificationCenter.defaultCenter removeObserver:hide];
            [NSNotificationCenter.defaultCenter removeObserver:unhide];
        }
    };
    return std::shared_ptr<Watch>(new Watch{observe(NSApplicationDidHideNotification, true),
                                            observe(NSApplicationDidUnhideNotification, false)});
}

} // namespace panbooru::app
