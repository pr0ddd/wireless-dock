// SPDX-License-Identifier: GPL-3.0-only
// In-memory CoreText rendering, no screens, capture devices or windows.
#import <Foundation/Foundation.h>
#import <CoreText/CoreText.h>
#import <ImageIO/ImageIO.h>
#include "encoder.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <memory>
#include <zlib.h>

namespace {
using namespace wd::capture;
using namespace std::chrono_literals;
namespace fs = std::filesystem;
constexpr int width = 1920, height = 1080, fps = 90, frameCount = 4;
constexpr int tileWidth = 480, tileHeight = 360;
constexpr unsigned bgCode = 0x141923, bgLines = 0x676767, bgText = 0xffffff;

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

struct Pixel {
    uint8_t b, g, r, a;
    explicit Pixel(unsigned c = 0) : b(c), g(c >> 8), r(c >> 16), a(255) {}
};
static_assert(sizeof(Pixel) == 4);

struct Canvas {
    int w, h;
    std::vector<Pixel> pixels;
    CGContextRef context;
    explicit Canvas(int x = width, int y = height) : w(x), h(y), pixels(w*h) {
        auto color = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        context = CGBitmapContextCreate(pixels.data(), w, h, 8, w*4, color,
                                       kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst);
        CGColorSpaceRelease(color);
        require(context, "Could not create sRGB bitmap");
        CGContextSetShouldSmoothFonts(context, false);
        CGContextSetShouldAntialias(context, true);
    }
    Canvas(const Canvas&) = delete;
    ~Canvas() { CGContextRelease(context); }
    Pixel& at(int x, int y) { return pixels[y*w+x]; }
    void rect(int x, int y, int dx, int dy, unsigned c) {
        Pixel p(c);
        CGContextSetRGBFillColor(context, p.r/255., p.g/255., p.b/255., 1);
        CGContextFillRect(context, CGRectMake(x,h-y-dy,dx,dy));
    }
    double label(double x, int baseline, NSString* s, int px, unsigned c,
                 CFStringRef family = CFSTR("Menlo-Regular")) {
        Pixel p(c);
        auto font = CTFontCreateWithName(family, px, nullptr);
        auto ink = CGColorCreateSRGB(p.r/255., p.g/255., p.b/255., 1);
        NSDictionary* attrs = @{(__bridge NSString*)kCTFontAttributeName: (__bridge id)font,
                               (__bridge NSString*)kCTForegroundColorAttributeName: (__bridge id)ink};
        NSAttributedString* text = [[NSAttributedString alloc] initWithString:s attributes:attrs];
        auto line = CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)text);
        CGContextSetTextPosition(context, x, h-baseline);
        CTLineDraw(line, context);
        double advance = CTLineGetTypographicBounds(line, nullptr, nullptr, nullptr);
        CFRelease(line);
        CGColorRelease(ink);
        CFRelease(font);
        return advance;
    }
    void png(const fs::path& path) {
        CGContextFlush(context);
        auto image = CGBitmapContextCreateImage(context);
        NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path.c_str()]];
        auto output = CGImageDestinationCreateWithURL((__bridge CFURLRef)url, CFSTR("public.png"), 1, nullptr);
        require(image && output, "PNG output unavailable");
        CGImageDestinationAddImage(output, image, nullptr);
        auto ok = CGImageDestinationFinalize(output);
        CFRelease(output);
        CGImageRelease(image);
        require(ok, "PNG finalization failed");
    }
};

void render(Canvas& canvas, int frame) {
    canvas.rect(0,0,width,height,bgCode);
    for (int y = 0; y < height; y += tileHeight) {
        for (int x = 0; x < width; x += tileWidth) {
            unsigned track = y / tileHeight * 4 + x / tileWidth;
            int shift = (frame + track) % 4;
            int px = 14 + int(track % 3);
            double pen = x + 24 + shift;
            auto run = [&](NSString* text, unsigned c, int row) {
                pen += canvas.label(pen, y+31+row*23, text, px, c);
            };
            run(@"const ",0xfe77ba,0);
            run(@"dock",0x80dbff,0);
            run(@" = ",0xe4e9ef,0);
            run(@"connect",0xffc674,0);
            run(@"(",0xe4e9ef,0);
            run(@"'MacBook'",0x84f493,0);
            run(@")",0xe4e9ef,0);
            pen = x+24+shift;
            run(@"if ",0xfe77ba,1);
            run(@"(dock.",0xdde8f7,1);
            run(@"ready",0x62bcff,1);
            run(@") {",0xdde8f7,1);
            pen = x+24+shift;
            run(@"  await ",0xff788a,2);
            run(@"dock.",0xb9c7d8,2);
            run(@"send",0xffd76f,2);
            run(@"(",0xe4e9ef,2);
            run([NSString stringWithFormat:@"frame[%u]",track*4+frame],0x41e3e1,2);
            run(@")",0xe4e9ef,2);
            pen = x+24+shift;
            run(@"}",0xdde8f7,3);
            pen = x+24+shift;
            run(@"// Тонкие штрихи  1px  2px  3px",0x68b890,4);

            canvas.rect(x, y+148, tileWidth, 74, bgLines);
            // Nearly equal luma. Loss of chromatic resolution is easy to see.
            for (int band = 0; band < 3; ++band) {
                int stroke = band+1;
                for (int j = 0; j < 136; ++j) {
                    const unsigned ink = ((j + frame)/stroke)%2 ? 0xee324b : 0x225eed;
                    canvas.rect(x+24+148*band+j,y+165,1,40,ink);
                }
            }
            canvas.rect(x,y+222,tileWidth,138,bgText);
            canvas.label(x+24+shift,y+252,@"Мелкий текст без подсветки синтаксиса.",14,0);
            canvas.label(x+24+shift,y+276,@"Aa Бб   0O  1Il|   []{}()   0123456789",13,0);
            canvas.label(x+24+shift,y+303,@"if (width < 1080) return false",16,0);
            canvas.label(x+24+shift,y+332,@"window.focus()    90 Hz",18,0);
        }
    }
    CGContextFlush(canvas.context);
}

// Simulate the app's two input formats from the exact same rendered desktop.
// In 420v, average the 2x2 chroma block before quantization, preserving every Y'.
CVPixelBufferRef surface(Canvas& src, bool full, int offset=0) {
    NSDictionary* attrs = @{(__bridge NSString*)kCVPixelBufferIOSurfacePropertiesKey: @{}};
    CVPixelBufferRef image = nullptr;
    auto fmt = full ? kCVPixelFormatType_32BGRA : kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
    require(CVPixelBufferCreate(nullptr,width,height,fmt,(__bridge CFDictionaryRef)attrs,&image) == 0,
            "CVPixelBufferCreate failed");
    detail::SdrColor::for_codec(Codec::HEVC).tag_pattern(image);
    require(CVPixelBufferLockBaseAddress(image,0) == 0, "CVPixelBufferLock failed");
    if (full) {
        auto data = static_cast<uint8_t*>(CVPixelBufferGetBaseAddress(image));
        for (int y = 0; y < height; ++y)
            memcpy(data + y*CVPixelBufferGetBytesPerRow(image), &src.at(0,(y+offset)%height), width*4);
    } else {
        const auto stride = CVPixelBufferGetBytesPerRowOfPlane(image,0);
        for (int y = 0; y < height; y += 2) {
            auto line = static_cast<uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(image,0)) + y*stride;
            auto uv = static_cast<uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(image,1)) +
                      y/2*CVPixelBufferGetBytesPerRowOfPlane(image,1);
            for (int x = 0; x < width; x += 2) {
                double b = 0, r = 0;
                for (int k = 0; k < 4; ++k) {
                    Pixel p = src.at(x+(k%2),(y+k/2+offset)%height);
                    double l = .2126*p.r+.7152*p.g+.0722*p.b;
                    line[(k/2)*stride + x+(k%2)] = std::lround(16 + 219*l/255.);
                    b += p.b-l;
                    r += p.r-l;
                }
                uv[x] = std::lround(128 + 112*b/(4*255.*(1-.0722)));
                uv[x+1] = std::lround(128 + 112*r/(4*255.*(1-.2126)));
            }
        }
    }
    CVPixelBufferUnlockBaseAddress(image,0);
    return image;
}

void encode(const fs::path& dir, bool full, std::array<Canvas, frameCount>& sources) {
    const std::string name = full ? "444" : "420";
    Config cfg{0,width,height,fps,45000000,Codec::HEVC};
    cfg.yuv444 = full;
    std::ofstream out(dir/(name+".hevc"), std::ios::binary);
    require(out.good(), "Cannot write elementary stream");
    std::vector<size_t> sizes;
    std::vector<uint64_t> elapsed;
    Callbacks cb{};
    cb.video = [&](const uint8_t* data, size_t n, uint64_t, bool) {
        sizes.push_back(n);
        out.write(reinterpret_cast<const char*>(data), n);
    };
    cb.error = [](const std::string& msg) { std::cerr << msg << '\n'; };
    std::array<CVPixelBufferRef, frameCount> images{};
    for (int i = 0; i < frameCount; ++i) images[i] = surface(sources[i],full);
    detail::Encoder encoder;
    encoder.measure_latency = [&](uint64_t time) { elapsed.push_back(time); };
    std::string error;
    if (!encoder.open(cfg,std::move(cb),error)) throw std::runtime_error(error);
    const auto start = detail::clock_us();
    for (int i = 0; i < frameCount; ++i) {
        auto deadline = std::chrono::steady_clock::now() + 1s;
        while (encoder.busy() && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(500us);
        require(encoder.submit(images[i],start+1000000ULL*i/fps),"Encoder submission failed");
        std::this_thread::sleep_for(12ms);
    }
    encoder.finish();
    for (auto image : images) CVPixelBufferRelease(image);
    out.flush();
    const auto stats = encoder.stats();
    require(out.good() && stats.hardware && stats.encoded == frameCount && stats.keyframes == 1 &&
            !encoder.failed() && elapsed.size() == frameCount && sizes.size() == frameCount,
            "No complete hardware-encoded GOP");
    for (int i = 0; i < frameCount; ++i)
        printf("%s,%d,%zu,%llu\n",name.c_str(),i+1,sizes[i],elapsed[i]);
}

struct Errors {
    uint64_t count = 0, rgb = 0;
    double luma = 0;
    void sample(Pixel a, Pixel b) {
        ++count;
        const int dr = int(a.r)-b.r, dg = int(a.g)-b.g, db = int(a.b)-b.b;
        rgb += std::abs(dr) + std::abs(dg) + std::abs(db);
        luma += std::abs(.2126*dr + .7152*dg + .0722*db);
    }
    void report(std::string_view type, std::string_view group) const {
        require(count > 0, "Empty test region");
        std::cout << type << ',' << group << ',' << count << ',' << rgb/(3.*count) << ','
                  << luma/count << '\n';
    }
};

struct Metrics {
    Errors code, mono;
    Errors lines[3];
    void compare(Canvas& src, Canvas& out, int offset=0) {
        const Pixel bg(bgCode);
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                Pixel a = src.at(x,(y+offset)%height), b = out.at(x,y);
                int row = (y+offset) % tileHeight, col = x % tileWidth;
                if (row >= 8 && row < 140) {
                    if (std::max({std::abs(a.r-bg.r), std::abs(a.g-bg.g), std::abs(a.b-bg.b)}) > 8)
                        code.sample(a,b);
                } else if (row >= 165 && row < 205 && col >= 24) {
                    int band = (col - 24) / 148;
                    if (band < 3 && (col - 24) % 148 < 136) lines[band].sample(a,b);
                } else if (row >= 230 && row < 352 && a.r < 247) mono.sample(a,b);
            }
        }
    }
    void report(const char* type) const {
        code.report(type,"code");
        mono.report(type,"monochrome");
        for (int i = 0; i < 3; ++i) lines[i].report(type,std::to_string(i+1)+"px");
    }
};

// Fixed, periodic height map and a moving virtual camera. The texture covers
// the full frame. There is no independent random noise injected between frames.
class Terrain {
    static constexpr int side = 1024;
    Canvas tile{side,side};
    CGImageRef image;
    static float noise(int x, int y, int spacing) {
        const unsigned mask=side/spacing-1;
        auto sample=[=](unsigned i, unsigned j) {
            uint32_t v=0x731a42e1u+spacing*0x7f4a7c15u+(i&mask)*0x9e3779b9u+(j&mask)*0x85ebca6bu;
            v=(v^(v>>16))*0x7feb352du;
            v=(v^(v>>15))*0x846ca68bu;
            return (v^(v>>16))/2147483648.f-1.f;
        };
        auto smooth=[](float v) { return v*v*(3.f-2.f*v); };
        const float u=smooth(float(x%spacing)/spacing), v=smooth(float(y%spacing)/spacing);
        const int i=x/spacing, j=y/spacing;
        return (sample(i,j)*(1-u)+sample(i+1,j)*u)*(1-v)
             + (sample(i,j+1)*(1-u)+sample(i+1,j+1)*u)*v;
    }
public:
    Terrain() {
        std::vector<float> elevation(side*side);
        for (int y=0;y<side;++y) for (int x=0;x<side;++x) {
            float h=0, amp=1;
            for (int spacing=128;spacing;spacing/=2) {
                h+=amp*noise(x,y,spacing);
                amp*=.65f;
            }
            elevation[y*side+x]=h;
        }
        constexpr unsigned palette[]={
            0x082968,0x106896,0x12a6b0,0x67d9c6,0xf4cf86,0x8db353,0x286950,0xb56537,0xf8e8d6};
        auto at=[&](int x,int y){return elevation[(y&(side-1))*side+(x&(side-1))];};
        for (int y=0;y<side;++y) for (int x=0;x<side;++x) {
            const float color=std::clamp(3.75f+at(x,y)*2.65f,0.f,7.99f);
            const int i=int(color);
            const float f=color-i;
            const Pixel a(palette[i]),b(palette[i+1]);
            const float shade=std::clamp((at(x-1,y-1)-at(x+1,y+1))*155.f,-80.f,80.f);
            auto mix=[=](int l,int r) { return std::clamp(int(l+(r-l)*f+shade),0,255); };
            auto& p=tile.at(x,y);
            p.r=mix(a.r,b.r);
            p.g=mix(a.g,b.g);
            p.b=mix(a.b,b.b);
        }
        image=CGBitmapContextCreateImage(tile.context);
        require(image,"Could not build terrain texture");
    }
    Terrain(const Terrain&)=delete;
    ~Terrain(){ CGImageRelease(image); }
    void draw(Canvas& frame,int index) const {
        const double t=double(index)/fps, zoom=1.14+.24*std::sin(5.3*t);
        CGContextRef g=frame.context;
        CGContextSaveGState(g);
        CGContextSetBlendMode(g,kCGBlendModeCopy);
        CGContextSetInterpolationQuality(g,kCGInterpolationLow);
        CGContextTranslateCTM(g,width/2,height/2);
        CGContextRotateCTM(g,.84*t);
        CGContextScaleCTM(g,zoom,zoom);
        CGContextTranslateCTM(g,-473*t,-186*t);
        CGContextDrawTiledImage(g,CGRectMake(0,0,side,side),image);
        CGContextRestoreGState(g);
        CGContextFlush(g);
    }
};

// For RGB compute a single MSE over all samples before converting to dB.
// The Y' metric is a weighted combination of the decoded RGB residuals.
struct MotionError {
    uint64_t absRGB=0, sqRGB=0, count=0;
    double absY=0, sqY=0;
    void compare(const Canvas& src,const Canvas& decoded) {
        count+=src.pixels.size();
        for(size_t i=0;i<src.pixels.size();++i) {
            const auto a=src.pixels[i],b=decoded.pixels[i];
            const int dr=int(a.r)-b.r,dg=int(a.g)-b.g,db=int(a.b)-b.b;
            absRGB+=std::abs(dr)+std::abs(dg)+std::abs(db);
            sqRGB+=dr*dr+dg*dg+db*db;
            const double dy=.2126*dr+.7152*dg+.0722*db;
            absY+=std::abs(dy);
            sqY+=dy*dy;
        }
    }
    void report() const {
        auto psnr=[](double mse){ return 10*std::log10(255.*255./mse); };
        std::cout<<absRGB/(3.*count)<<','<<psnr(sqRGB/(3.*count))<<','
                 <<absY/count<<','<<psnr(sqY/count);
    }
};

uLong frameCrc(uLong previous,const Canvas& frame) {
    return crc32(previous,reinterpret_cast<const Bytef*>(frame.pixels.data()),
                 unsigned(frame.pixels.size()*sizeof(Pixel)));
}

// Both clips represent 2 s at 90 updates/s. Keep the profile's hardware FPS hints.
// The scrolling workload changes pages every half-second.
constexpr int clipFrames=2*fps;
int scrollOffset(int i) { return (i*13 + (i/45)*161) % height; }
void runClip(const fs::path& path, bool full, unsigned mbps, bool motion) {
    require(mbps>=5 && mbps<=200,"Invalid Mbps");
    Config cfg{0,width,height,full?240u:144u,mbps*1000000,Codec::HEVC};
    cfg.yuv444=full;
    auto pages=std::make_unique<Canvas[]>(motion ? 1:4);
    auto terrain=motion ? std::make_unique<Terrain>() : nullptr;
    uLong checksum=0;
    if(!motion) for(int i=0;i<4;++i) render(pages[i],i);
    std::ofstream out(path,std::ios::binary);
    std::vector<uint64_t> times;
    Callbacks cb{};
    cb.video=[&](const uint8_t* data,size_t n,uint64_t,bool){
        out.write(reinterpret_cast<const char*>(data),n);
    };
    cb.error=[](const std::string& msg){ std::cerr<<msg<<'\n'; };
    detail::Encoder encoder;
    encoder.measure_latency=[&](uint64_t t){ times.push_back(t); };
    std::string error;
    if(!encoder.open(cfg,std::move(cb),error)) throw std::runtime_error(error);
    const auto start=detail::clock_us();
    for(int i=0;i<clipFrames;++i) {
        @autoreleasepool {
            auto& src=pages[motion ? 0:i/45];
            if (motion) {
                terrain->draw(src,i);
                checksum=frameCrc(checksum,src);
            }
            auto image=surface(src,full,motion ? 0:scrollOffset(i));
            const auto deadline=std::chrono::steady_clock::now()+2s;
            while(encoder.busy() && std::chrono::steady_clock::now()<deadline)
                std::this_thread::sleep_for(500us);
            const bool ok=encoder.submit(image,start+1000000ULL*i/fps);
            CVPixelBufferRelease(image);
            require(ok,"Submission failed");
            std::this_thread::sleep_for(10ms);
        }
    }
    encoder.finish();
    out.flush();
    const auto stats=encoder.stats();
    require(out.good() && stats.hardware && stats.encoded==clipFrames && !encoder.failed() &&
            times.size()==clipFrames,"Incomplete test sequence");
    std::sort(times.begin(),times.end());
    std::cout<<stats.bytes*8.*fps/clipFrames/1e6<<','<<times[(times.size()*95-1)/100]/1000.;
    if (motion) std::cout<<','<<checksum;
    std::cout<<'\n';
}
void scoreMotion() {
    Terrain terrain;
    Canvas frame,decoded;
    MotionError scores;
    uLong checksum=0;
    for(int i=0;i<clipFrames;++i) {
        terrain.draw(frame,i);
        checksum=frameCrc(checksum,frame);
        require(std::fread(decoded.pixels.data(),sizeof(Pixel),width*height,stdin)==width*height,
                "Truncated motion sequence");
        scores.compare(frame,decoded);
    }
    require(std::fgetc(stdin)==EOF && std::feof(stdin),"Unexpected extra decoded frames");
    scores.report();
    std::cout<<','<<checksum<<'\n';
}
void scoreScroll(){
    Metrics metrics;
    Canvas page,decoded;
    for(int i=0;i<clipFrames;++i){
        if(i%45==0) render(page,i/45);
        require(std::fread(decoded.pixels.data(),sizeof(Pixel),width*height,stdin)==width*height,
                "Truncated scroll");
        metrics.compare(page,decoded,scrollOffset(i));
    }
    require(std::fgetc(stdin)==EOF && std::feof(stdin),"Unexpected extra decoded frames");
    metrics.report("scroll");
}

void panel(const fs::path& path, const std::array<Canvas,3>& frames, int scale) {
    constexpr int pad = 28, gap = 16, top = 151;
    int sampleHeight = scale == 1 ? tileHeight : (76+38+50)*scale;
    Canvas chart(2*pad+2*gap+tileWidth*3,top+sampleHeight+pad);
    chart.rect(0,0,chart.w,chart.h,0xe9edf2);
    chart.label(pad,49,@"Чёткость цветного текста",30,0x141923,CFSTR("HelveticaNeue-Bold"));
    NSString* subtitle = scale == 1 ? @"Кадр 4 из 4   ·   Фрагменты 1∶1"
                                      : @"Кадр 4 из 4   ·   Фрагменты ×4 без сглаживания";
    chart.label(pad,82,subtitle,17,0x42546a,CFSTR("HelveticaNeue"));
    chart.label(chart.w-419,49,@"HEVC  /  1920 × 1080  /  45 Мбит/с",18,0x42546a);
    chart.rect(pad,101,chart.w-2*pad,1,0xc0c9d5);
    NSString* labels[] = {@"Исходный текст", @"HEVC  4∶2∶0", @"HEVC  4∶4∶4"};
    for (int n = 0; n < 3; ++n)
        chart.label(pad+(tileWidth+gap)*n,135,labels[n],19,0x141923,CFSTR("HelveticaNeue-Bold"));
    CGContextFlush(chart.context);
    for (int n = 0; n < 3; ++n) {
        int left = pad+(tileWidth+gap)*n;
        int line = top;
        auto rows = [&](int x0,int y0,int length) {
            for (int y = 0; y < length*scale; ++y)
                for (int x = 0; x < tileWidth; ++x)
                    chart.at(left+x,line+y) = frames[n].pixels[(y0+y/scale)*width+x0+x/scale];
            line += length*scale;
        };
        if (scale == 1) rows(0,0,tileHeight);
        else {
            rows(20,9,76);
            rows(36,166,38);
            rows(20,232,50);
        }
    }
    chart.png(path);
}

void report(const fs::path& in, const fs::path& out) {
    std::array<Canvas,3> frames;
    std::ifstream files[] = {std::ifstream(in/"rgb.bgra",std::ios::binary),
                             std::ifstream(in/"420.bgra",std::ios::binary),
                             std::ifstream(in/"444.bgra",std::ios::binary)};
    Metrics a,b;
    for (int i = 0; i < frameCount; ++i) {
        for (int j = 0; j < 3; ++j) {
            files[j].read(reinterpret_cast<char*>(frames[j].pixels.data()), width*height*4);
            require(files[j].good(),"Missing source or decoded pixels");
        }
        a.compare(frames[0], frames[1]);
        b.compare(frames[0], frames[2]);
    }
    std::cout << "format,region,pixels,mean_absolute_rgb_error,mean_absolute_luma_error\n";
    a.report("420");
    b.report("444");
    panel(out/"text-1x.png",frames,1);
    panel(out/"text-4x.png",frames,4);
}
} // namespace

int main(int argc, char** argv) {
    @autoreleasepool {
        try {
            if (argc == 3 && std::string_view(argv[1]) == "encode") {
                fs::path dir(argv[2]);
                std::array<Canvas,frameCount> frames;
                std::ofstream source(dir/"rgb.bgra",std::ios::binary);
                for (int i = 0; i < frameCount; ++i) {
                    render(frames[i],i);
                    source.write(reinterpret_cast<const char*>(frames[i].pixels.data()),width*height*4);
                }
                source.close();
                require(source.good(),"Could not write test frame");
                printf("format,frame,bytes,encode_us\n");
                encode(dir,false,frames);
                encode(dir,true,frames);
            } else if(argc==5 && (std::string_view(argv[1])=="scroll" || std::string_view(argv[1])=="motion")){
                std::string_view mode(argv[3]);
                require(mode=="420" || mode=="444","Invalid HEVC mode");
                runClip(argv[2],mode=="444",std::stoul(argv[4]),std::string_view(argv[1])=="motion");
            } else if(argc==2 && std::string_view(argv[1])=="score-motion"){
                scoreMotion();
            } else if(argc==3 && std::string_view(argv[1])=="sample-motion"){
                Terrain terrain;
                Canvas frame;
                terrain.draw(frame,45);
                frame.png(argv[2]);
            } else if(argc==2 && std::string_view(argv[1])=="score-scroll"){
                scoreScroll();
            } else if (argc == 4 && std::string_view(argv[1]) == "report") {
                report(argv[2],argv[3]);
            } else return 2;
        } catch (const std::exception& e) {
            std::cerr << e.what() << '\n';
            return 1;
        }
    }
}
