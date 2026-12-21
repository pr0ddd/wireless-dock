#import <ColorSync/ColorSync.h>
#import <Foundation/Foundation.h>
#import <CoreGraphics/CoreGraphics.h>
int main() {
    @autoreleasepool {
        CGDirectDisplayID screens[32]; uint32_t count=0;
        if(CGGetActiveDisplayList(32,screens,&count)!=kCGErrorSuccess || !count) return 1;
        for(uint32_t i=0;i<count;i++){
            auto id=screens[i]; auto bounds=CGDisplayBounds(id);
            auto color=CGDisplayCopyColorSpace(id);
            if(!color) continue;
            NSString *profile=CFBridgingRelease(CGColorSpaceCopyName(color));
            auto data=CGColorSpaceCopyICCData(color);
            NSString *label=@"unknown";
            if(data){
                id cs=CFBridgingRelease(ColorSyncProfileCreate(data,nullptr));
                if(cs) label=CFBridgingRelease(ColorSyncProfileCopyDescriptionString((__bridge ColorSyncProfileRef)cs));
                CFRelease(data);
            }
            printf("x=%.0f y=%.0f %s  ICC=%s space=%s\n",bounds.origin.x,bounds.origin.y,
                   CGDisplayIsBuiltin(id)?"built-in":"external",[label UTF8String],[profile UTF8String]?:"unnamed");
            CGColorSpaceRelease(color);
        }
    }
}
