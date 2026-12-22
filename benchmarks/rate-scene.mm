// SPDX-License-Identifier: GPL-3.0-only
// Standalone visual load on the three active Wireless Dock desktops.
// No capture, media files, input injection, changes to display settings or focus.
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include "layout.hpp"
#include <array>
#include <cmath>
#include <cstring>
#include <cstdio>

namespace {
NSColor* rgb(int hex) {
    return [NSColor colorWithSRGBRed:((hex>>16)&255)/255. green:((hex>>8)&255)/255.
                               blue:(hex&255)/255. alpha:1];
}
void label(NSString* text, int x, int y, int size, int color) {
    [text drawAtPoint:NSMakePoint(x,y) withAttributes:@{
        NSForegroundColorAttributeName:rgb(color),
        NSFontAttributeName:[NSFont monospacedSystemFontOfSize:size weight:NSFontWeightRegular]}];
}
// Make a pair of identical pages so a linear translation loops seamlessly.
CGImageRef page(int width,int height,int index,bool art){
    auto space=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    auto ctx=CGBitmapContextCreate(nullptr,width,height*2,8,width*4,space,kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(space);
    if(!ctx) return nullptr;
    [NSGraphicsContext saveGraphicsState];
    NSGraphicsContext.currentContext=[NSGraphicsContext graphicsContextWithCGContext:ctx flipped:NO];
    [rgb(0x0d1523) setFill];
    NSRectFill(NSMakeRect(0,0,width,2*height));
    if(art){
        // Deterministic field of small, anti-aliased strokes at several scales.
        unsigned seed=49381+index;
        auto rnd=[&](){seed=1664525*seed+1013904223;return double(seed>>8)/16777216.;};
        for(int i=0;i<width*height/22;++i){
            double x=rnd()*width,y=rnd()*height;
            double a=std::sin(x*.004+index)+std::cos(y*.012)+0.4*std::sin((x+y)*.018);
            double len=4+30*rnd();
            CGContextSetRGBStrokeColor(ctx,.52+.4*std::sin(a+index),.3+.64*rnd(),.5+.45*std::cos(a),.3+.5*rnd());
            CGContextSetLineWidth(ctx,1+3*rnd());
            CGContextMoveToPoint(ctx,x,y);
            CGContextAddLineToPoint(ctx,x+len*std::cos(a),y+len*std::sin(a));
            CGContextStrokePath(ctx);
        }
    }else{
        for(int y=8,line=0;y<height-20;y+=24,++line){
            label([NSString stringWithFormat:@"%03d",line+1],18,y,13,0x8094af);
            label(@[@"const  window = dock.activeDisplay()",@"    let size = stream.frameSize",
                    @"    // Проверка движения и цвета", @"    if (render.ready) {",
                    @"        output.present(frame)",@"    }"][(line+index)%6],
                  62,y,15,line%3==0 ? 0x7fdbd8 : line%3==1 ? 0xe7eeff : 0xe6a8bb);
        }
    }
    [NSGraphicsContext restoreGraphicsState];
    CGContextFlush(ctx);
    auto bytes=static_cast<unsigned char*>(CGBitmapContextGetData(ctx));
    const auto half=CGBitmapContextGetBytesPerRow(ctx)*height;
    memcpy(bytes,bytes+half,half);
    auto image=CGBitmapContextCreateImage(ctx);
    CGContextRelease(ctx);
    return image;
}
CALayer* moving(int width,int height,int index,bool art){
    CALayer* layer=[CALayer layer];
    auto image=page(width,height,index,art);
    if(!image) return nil;
    layer.contents=(__bridge id)image;
    CGImageRelease(image);
    layer.frame=CGRectMake(0,0,width,height*2);
    auto motion=[CABasicAnimation animationWithKeyPath:@"transform.translation.y"];
    motion.fromValue=art?@(-height):@0;
    motion.toValue=art?@0:@(-height);
    motion.duration=art?2.:1.;
    motion.repeatCount=HUGE_VALF;
    motion.timingFunction=[CAMediaTimingFunction functionWithName:kCAMediaTimingFunctionLinear];
    if(@available(macOS 12,*)){
        float hz=index==1?240:144;
        motion.preferredFrameRateRange=CAFrameRateRangeMake(60,hz,hz);
    }
    [layer addAnimation:motion forKey:@"scroll"];
    return layer;
}
}

@interface TestView : NSView
@end
@implementation TestView
- (BOOL)acceptsFirstMouse:(NSEvent*)e { return YES; }
- (void)mouseDown:(NSEvent*)e {
    if(e.clickCount==2){ NSLog(@"Stopped by double click"); [NSApp terminate:nil]; }
}
@end

int main(int argc,char** argv){
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
        const bool stepped=argc==2 && !strcmp(argv[1],"--step");
        const int seconds=stepped?60:(argc==2?atoi(argv[1]):0);
        if(seconds<5 || seconds>120) return 2;
        std::array<NSScreen*,3> outputs{};
        for(NSScreen* s in NSScreen.screens){
            const auto id=[s.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
            if(CGDisplayIsBuiltin(id) || CGDisplayIsInMirrorSet(id) ||
               CGDisplayVendorNumber(id)!=wd::detail::dockVendor) continue;
            for(int i=0;i<3;i++){
                const auto role=std::array{"left","center","right"}[i];
                if(CGDisplayModelNumber(id)!=wd::detail::product(role) ||
                   CGDisplaySerialNumber(id)!=wd::detail::serial(role)) continue;
                if(outputs[i] || s.backingScaleFactor!=1 || s.frame.size.width!=(i==2?1080:1920) ||
                    s.frame.size.height!=(i==2?1920:1080))return 3;
                outputs[i]=s;
            }
        }
        auto windows=[NSMutableArray array];
        for(int i=0;i<3;++i){
            NSScreen* screen=outputs[i];
            if(!screen)return 4;
            const int w=screen.frame.size.width,h=screen.frame.size.height;
            auto window=[[NSPanel alloc] initWithContentRect:screen.frame
                styleMask:NSWindowStyleMaskBorderless|NSWindowStyleMaskNonactivatingPanel
                backing:NSBackingStoreBuffered defer:NO];
            [window setFrame:screen.frame display:NO];
            window.hidesOnDeactivate=NO;
            window.level=NSFloatingWindowLevel;
            auto view=[[TestView alloc] initWithFrame:NSMakeRect(0,0,w,h)];
            window.contentView=view;
            view.wantsLayer=YES;
            view.layer.masksToBounds=YES;
            const int split=(w==1080?456:520);
            auto code=moving(split,h,i,false);
            auto art=moving(w-split,h,i,true);
            if(!art || !code)return 5;
            art.position=CGPointMake(split+(w-split)/2.,h);
            [view.layer addSublayer:art];
            [view.layer addSublayer:code];
            CATextLayer* title=[CATextLayer layer];
            title.string=@"  Wireless Dock    •    Frame rate test    •    Double-click to exit";
            title.fontSize=18;
            title.foregroundColor=rgb(0xc3f5ef).CGColor;
            title.backgroundColor=rgb(0x0d1523).CGColor;
            title.frame=CGRectMake(0,0,w,34);
            [view.layer addSublayer:title];
            [windows addObject:window];
        }
        // Keep the content and the capture configuration constant. Only
        // the number of displays with moving content changes per step.
        auto setMotion=^(int count){
            [CATransaction begin];
            [CATransaction setDisableActions:YES];
            for(int i=0;i<3;++i){
                NSPanel* panel=windows[i];
                panel.contentView.layer.speed=(i==1 || (i==0 && count>=2) || count==3) ? 1 : 0;
            }
            [CATransaction commit];
            NSLog(@"Moving displays %d",count);
        };
        if(stepped){
            setMotion(1);
            for(int k=1;k<5;++k){
                [NSTimer scheduledTimerWithTimeInterval:k*12 repeats:NO block:^(NSTimer*){
                    setMotion(3-std::abs(2-k));
                }];
            }
        }
        for(NSPanel* window in windows) [window orderFrontRegardless];
        [CATransaction flush];
        NSLog(@"Rate scene ready for %d seconds",seconds);
        [NSNotificationCenter.defaultCenter addObserverForName:NSApplicationDidChangeScreenParametersNotification
            object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification*){
                for(NSPanel* w in windows) if(!w.screen ||
                    !NSEqualRects(w.screen.frame,w.frame) ||
                    CGDisplayIsBuiltin([w.screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue]))
                    { NSLog(@"Changed display"); [NSApp terminate:nil]; }
            }];
        [NSTimer scheduledTimerWithTimeInterval:seconds repeats:NO block:^(NSTimer* t){
            NSLog(@"Rate scene complete"); [NSApp terminate:nil];
        }];
        [NSApp run];
    }
    return 0;
}
