#include "macos.hpp"

#import <AppKit/AppKit.h>

#include <exception>
#include <thread>

namespace tormpv {

// libmpv dispatches window operations to the main queue. Run its blocking
// client loop on a worker so AppKit can service that queue until shutdown.
void run_with_cocoa(const std::function<void()>& playback) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        [NSApp finishLaunching];
        std::exception_ptr failure;
        std::thread worker([&] {
            @autoreleasepool {
                try {
                    playback();
                } catch (...) {
                    failure = std::current_exception();
                }
                dispatch_async(dispatch_get_main_queue(), ^{
                  [NSApp stop:nil];
                  // stop: takes effect after the current event is processed.
                  [NSApp postEvent:[NSEvent otherEventWithType:NSEventTypeApplicationDefined
                                                      location:NSZeroPoint
                                                 modifierFlags:0
                                                     timestamp:0
                                                  windowNumber:0
                                                       context:nil
                                                       subtype:0
                                                         data1:0
                                                         data2:0]
                           atStart:YES];
                });
            }
        });
        [NSApp run];
        worker.join();
        if (failure)
            std::rethrow_exception(failure);
    }
}

} // namespace tormpv
