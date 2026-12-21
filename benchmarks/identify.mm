// SPDX-License-Identifier: GPL-3.0-only
// Ten-second, nonactivating labels on native Wireless Dock displays only.
#import <AppKit/AppKit.h>
#include "layout.hpp"
#include <array>
#include <cstdio>

int main() {
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
        NSArray* names = @[@"LEFT", @"CENTER", @"RIGHT"];
        NSArray* colors = @[[NSColor colorWithSRGBRed:0.1 green:0.3 blue:0.95 alpha:1],
                            [NSColor colorWithSRGBRed:1 green:0.55 blue:0.04 alpha:1],
                            [NSColor colorWithSRGBRed:0.7 green:0.1 blue:0.86 alpha:1]];
        auto panels = [NSMutableArray<NSPanel*> array];
        for (NSScreen* screen in NSScreen.screens) {
            const auto did = [screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
            if (CGDisplayIsBuiltin(did) || CGDisplayIsInMirrorSet(did) ||
                CGDisplayVendorNumber(did) != wd::detail::dockVendor) continue;
            for (int i = 0; i < 3; ++i) {
                const auto role = std::array{"left","center","right"}[i];
                if (CGDisplayModelNumber(did) != wd::detail::product(role) ||
                    CGDisplaySerialNumber(did) != wd::detail::serial(role)) continue;
                NSRect rect = NSMakeRect(NSMidX(screen.frame)-248, NSMidY(screen.frame)-88,496,176);
                auto panel = [[NSPanel alloc] initWithContentRect:rect
                    styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel
                    backing:NSBackingStoreBuffered defer:NO];
                panel.ignoresMouseEvents = YES;
                panel.hidesOnDeactivate = NO;
                panel.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorFullScreenAuxiliary;
                panel.level = NSStatusWindowLevel;
                panel.backgroundColor = colors[i];
                auto label = [NSTextField labelWithString:names[i]];
                label.font = [NSFont boldSystemFontOfSize:64];
                label.textColor = (i == 1) ? NSColor.blackColor : NSColor.whiteColor;
                label.alignment = NSTextAlignmentCenter;
                label.frame = NSMakeRect(0,6,496,78);
                [panel.contentView addSubview:label];
                // Fixed reference bars above the label let the receiver check
                // both orientation and role without recording desktop images.
                for (int k = 0; k < 3; ++k) {
                    NSView* bar = [[NSView alloc] initWithFrame:NSMakeRect(174+k*52,104,44,44)];
                    bar.wantsLayer = YES;
                    NSColor* color = k == 0 ? NSColor.whiteColor : k == 1 ? NSColor.greenColor : NSColor.blackColor;
                    bar.layer.backgroundColor = color.CGColor;
                    [panel.contentView addSubview:bar];
                }
                [panel setFrame:rect display:NO];
                [panels addObject:panel];
                std::printf("%s id=%u x=%.0f y=%.0f\n",[names[i] UTF8String],did,rect.origin.x,rect.origin.y);
            }
        }
        if (!panels.count) return 2;
        for (NSPanel* panel in panels) [panel orderFrontRegardless];
        std::fflush(stdout);
        [NSTimer scheduledTimerWithTimeInterval:10 repeats:NO block:^(NSTimer*){
            for (NSPanel* panel in panels) [panel orderOut:nil];
            [NSApp terminate:nil];
        }];
        [NSApp run];
    }
}
