// SPDX-License-Identifier: GPL-3.0-only
#include "device.hpp"
#include "layout.hpp"
#include "placement.hpp"
#import <CoreGraphics/CoreGraphics.h>
#import <objc/runtime.h>
#include <cstring>
#include <stdexcept>

// Protocols describe just the selectors we use. No link-time references to
// private Objective-C classes. Check their runtime ABI before creating screens.
@protocol WDDescriptor
- (void)setDispatchQueue:(dispatch_queue_t)queue;
- (void)setName:(NSString*)name;
- (void)setVendorID:(unsigned)vendor;
- (void)setProductID:(unsigned)product;
- (void)setSerialNum:(unsigned)serial;
- (void)setMaxPixelsWide:(unsigned)width;
- (void)setMaxPixelsHigh:(unsigned)height;
- (void)setSizeInMillimeters:(CGSize)size;
- (void)setWhitePoint:(CGPoint)p;
- (void)setRedPrimary:(CGPoint)p;
- (void)setGreenPrimary:(CGPoint)p;
- (void)setBluePrimary:(CGPoint)p;
@end

@protocol WDMode
- (instancetype)initWithWidth:(unsigned)width height:(unsigned)height refreshRate:(double)hz;
@end

@protocol WDSettings
- (void)setHiDPI:(unsigned)enabled;
- (void)setModes:(NSArray*)modes;
@end

@protocol WDDisplay
- (instancetype)initWithDescriptor:(id<WDDescriptor>)descriptor;
- (BOOL)applySettings:(id<WDSettings>)settings;
- (unsigned)displayID;
- (unsigned)vendorID;
- (unsigned)productID;
- (unsigned)serialNum;
@end

namespace wd {
namespace {
bool supports(NSString* name, Protocol* protocol) {
    Class cls = NSClassFromString(name);
    if (!cls) return false;
    unsigned count = 0;
    auto methods = protocol_copyMethodDescriptionList(protocol, YES, YES, &count);
    bool ok = count > 0;
    for (unsigned i = 0; i < count && ok; ++i) {
        Method method = class_getInstanceMethod(cls, methods[i].name);
        ok = method && std::strcmp(method_getTypeEncoding(method), methods[i].types) == 0;
    }
    free(methods);
    return ok;
}
} // namespace

bool DisplayManager::nativeAvailable() noexcept {
    @autoreleasepool {
        return supports(@"CGVirtualDisplayDescriptor", @protocol(WDDescriptor)) &&
               supports(@"CGVirtualDisplaySettings", @protocol(WDSettings)) &&
               supports(@"CGVirtualDisplayMode", @protocol(WDMode)) &&
               supports(@"CGVirtualDisplay", @protocol(WDDisplay));
    }
}

namespace {
struct Configuration {
    __strong id<WDDescriptor> descriptor;
    __strong id<WDSettings> settings;
};

Configuration prepare(const DisplaySpec& spec) {
    @try {
        id<WDDescriptor> descriptor = [[NSClassFromString(@"CGVirtualDisplayDescriptor") alloc] init];
        [descriptor setDispatchQueue:dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0)];
        [descriptor setName:[NSString stringWithFormat:@"Wireless Dock %s", spec.role.c_str()]];
        [descriptor setVendorID:detail::dockVendor];
        [descriptor setProductID:detail::product(spec.role)];
        [descriptor setSerialNum:detail::serial(spec.role)];
        [descriptor setMaxPixelsWide:spec.pixelWidth()];
        [descriptor setMaxPixelsHigh:spec.pixelHeight()];
        [descriptor setSizeInMillimeters:CGSizeMake(spec.width * .254, spec.height * .254)];
        // sRGB primaries, D65 white.
        [descriptor setWhitePoint:CGPointMake(.3127, .3290)];
        [descriptor setRedPrimary:CGPointMake(.640, .330)];
        [descriptor setGreenPrimary:CGPointMake(.300, .600)];
        [descriptor setBluePrimary:CGPointMake(.150, .060)];

        id<WDMode> mode = [(id<WDMode>)[NSClassFromString(@"CGVirtualDisplayMode") alloc]
                           initWithWidth:spec.width height:spec.height refreshRate:spec.fps];
        id<WDSettings> settings = [[NSClassFromString(@"CGVirtualDisplaySettings") alloc] init];
        if (!descriptor || !settings || !mode)
            throw std::runtime_error("Cannot initialize virtual display settings for " + spec.role);
        [settings setHiDPI:spec.hidpi ? 1 : 0];
        [settings setModes:@[mode]];

        return {descriptor, settings};
    } @catch (NSException* e) {
        throw std::runtime_error("Cannot configure virtual display: " + std::string(e.name.UTF8String));
    }
}
} // namespace

void detail::prepareNative(const std::vector<DisplaySpec>& specs) {
    @autoreleasepool {
        validateLayout(specs);
        if (!DisplayManager::nativeAvailable()) throw std::runtime_error("Incompatible CGVirtualDisplay API");
        for (const auto& spec : specs) (void)prepare(spec);
    }
}

detail::Device detail::createNative(const DisplaySpec& spec) {
    @try {
        const auto [descriptor, settings] = prepare(spec);
        id<WDDisplay> display = [(id<WDDisplay>)[NSClassFromString(@"CGVirtualDisplay") alloc]
                                 initWithDescriptor:descriptor];
        if (!display || ![display applySettings:settings] || ![display displayID]) {
            throw std::runtime_error("WindowServer rejected virtual display or mode for " + spec.role);
        }
        return {{spec, [display displayID]}, display};
    } @catch (NSException* e) {
        throw std::runtime_error("Virtual display API exception: " + std::string(e.name.UTF8String));
    }
}

bool detail::ownsNativeDisplay(const Device& device) {
    // In independent output mode Quartz may not yet publish the EDID.
    // Check the retained CGVirtualDisplay itself before trying to extend it.
    id<WDDisplay> display = device.owner;
    const auto& active = device.active;
    return display && active.id && [display displayID] == active.id &&
           [display vendorID] == dockVendor && [display productID] == product(active.spec.role) &&
           [display serialNum] == serial(active.spec.role);
}

bool detail::updateNativeRefresh(Device& device, const DisplaySpec& spec) {
    const auto& prior = device.active.spec;
    if (!device.owner || prior.role != spec.role || prior.width != spec.width ||
        prior.height != spec.height || prior.hidpi != spec.hidpi) return false;
    @try {
        id<WDDisplay> display = device.owner;
        if ([display displayID] != device.active.id) return false;
        return [display applySettings:prepare(spec).settings];
    } @catch (NSException*) {
        return false;
    }
}
} // namespace wd
