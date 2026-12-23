// SPDX-License-Identifier: GPL-3.0-only
#import <AppKit/AppKit.h>
#include "focus_panel.hpp"
#include <cstdio>

int main(){
    @autoreleasepool {
        [NSApplication sharedApplication];
        // Inspect the production panel without taking mouse or keyboard focus.
        wd::FocusPanel panel;
        if(panel.activating() || panel.hidden() || panel.relative() || panel.key()){
            std::fprintf(stderr,"Unexpected initial focus panel state\n");
            return 1;
        }
        if(panel.exclusive()) return 3;
        panel.hide();
        if(panel.hidden() || panel.relative() || panel.key()) return 2;
    }
    return 0;
}
