#import "SnowBridge.h"

#include "frame.h"
#include "panel.h"
#include "solar.h"
#include "gallery_time.h"
#include "follow.h"
#include "meili_meta.h"
#include "close_meta.h"
#include "wide_meta.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

@implementation SnowWeatherSnapshot
- (instancetype)init {
    if ((self = [super init])) {
        _feed = SnowWeatherFeedMissing;
        _temp = 0;
        _humidity = -1;
        _wind10 = -1;
        _dir = 0;
        _icon = 7;
        _issued = -1;
        _meteo = YES;
        _connected = NO;
        _fallback = NO;
        _daylight = -1;
        _city = @"";
    }
    return self;
}
@end

@implementation SnowSolarEvents
@end

namespace {

struct AlignedPack {
    unsigned char *bytes = nullptr;
    size_t length = 0;

    ~AlignedPack() {
        if (bytes) {
            std::free(bytes);
            bytes = nullptr;
        }
    }

    bool load(NSString *path, size_t expectedSize) {
        if (bytes && length == expectedSize) return true;
        NSData *data = [NSData dataWithContentsOfFile:path];
        if (!data || data.length != expectedSize) return false;

        void *aligned = nullptr;
        if (posix_memalign(&aligned, 16, expectedSize) != 0 || !aligned) return false;
        std::memcpy(aligned, data.bytes, expectedSize);

        if (bytes) std::free(bytes);
        bytes = static_cast<unsigned char *>(aligned);
        length = expectedSize;
        return true;
    }
};

static uint32_t gRGB565ToBGRA[65536];
static dispatch_once_t gLutOnce;

static void ensureColorLUT() {
    dispatch_once(&gLutOnce, ^{
        for (uint32_t u = 0; u < 65536; ++u) {
            uint32_t r5 = (u >> 11) & 31u;
            uint32_t g6 = (u >> 5) & 63u;
            uint32_t b5 = u & 31u;
            uint32_t r8 = (r5 << 3) | (r5 >> 2);
            uint32_t g8 = (g6 << 2) | (g6 >> 4);
            uint32_t b8 = (b5 << 3) | (b5 >> 2);
            // Little-endian BGRA (kCGBitmapByteOrder32Little | kCGImageAlphaNoneSkipFirst)
            gRGB565ToBGRA[u] = 0xFF000000u | (r8 << 16) | (g8 << 8) | b8;
        }
    });
}

static snow::Feed toCppFeed(SnowWeatherFeed f) {
    switch (f) {
        case SnowWeatherFeedDemo:     return snow::Feed::Demo;
        case SnowWeatherFeedForecast: return snow::Feed::Forecast;
        case SnowWeatherFeedTrial:    return snow::Feed::Trial;
        case SnowWeatherFeedCached:   return snow::Feed::Cached;
        case SnowWeatherFeedMissing:  return snow::Feed::Missing;
    }
    return snow::Feed::Missing;
}

static snow::Sync toCppSync(SnowTimeSync s) {
    switch (s) {
        case SnowTimeSyncLocal:   return snow::Sync::Local;
        case SnowTimeSyncOnline:  return snow::Sync::Online;
        case SnowTimeSyncWaiting: return snow::Sync::Waiting;
        case SnowTimeSyncHold:    return snow::Sync::Hold;
    }
    return snow::Sync::Local;
}

} // namespace

@interface SnowRenderer () {
    std::mutex _lock;
    AlignedPack _meiliPack;
    AlignedPack _closePack;
    AlignedPack _widePack;
    BOOL _sceneLoaded;
    SnowSceneID _activeScene;
    CGColorSpaceRef _colorSpace;
}
@end

@implementation SnowRenderer

+ (instancetype)shared {
    static SnowRenderer *instance = nil;
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        instance = [[SnowRenderer alloc] init];
    });
    return instance;
}

- (instancetype)init {
    if ((self = [super init])) {
        ensureColorLUT();
        _sceneLoaded = NO;
        _activeScene = SnowSceneMeili;
        _colorSpace = CGColorSpaceCreateDeviceRGB();
    }
    return self;
}

- (void)dealloc {
    if (_colorSpace) {
        CGColorSpaceRelease(_colorSpace);
        _colorSpace = NULL;
    }
}

- (BOOL)selectScene:(SnowSceneID)scene fromBundle:(NSBundle *)bundle {
    std::lock_guard<std::mutex> guard(_lock);

    if (_sceneLoaded && _activeScene == scene) {
        return YES;
    }

    NSString *resourceName = nil;
    size_t expectedSize = 0;
    AlignedPack *targetPack = nullptr;

    switch (scene) {
        case SnowSceneMeili:
            resourceName = @"MEILI30";
            expectedSize = meiliSize;
            targetPack = &_meiliPack;
            break;
        case SnowSceneGonggaClose:
            resourceName = @"GGCLOSE";
            expectedSize = closeSize;
            targetPack = &_closePack;
            break;
        case SnowSceneGonggaWide:
            resourceName = @"GGWIDE";
            expectedSize = wideSize;
            targetPack = &_widePack;
            break;
    }

    NSString *path = [bundle pathForResource:resourceName ofType:@"BIN"];
    if (!path) {
        path = [[NSBundle mainBundle] pathForResource:resourceName ofType:@"BIN"];
    }
    if (!path || !targetPack->load(path, expectedSize)) {
        return NO;
    }

    bool ok = false;
    switch (scene) {
        case SnowSceneMeili:
            ok = snow::selectMeili(targetPack->bytes);
            break;
        case SnowSceneGonggaClose:
            ok = snow::selectClose(targetPack->bytes);
            break;
        case SnowSceneGonggaWide:
            ok = snow::selectWide(true, targetPack->bytes);
            break;
    }

    if (ok) {
        _sceneLoaded = YES;
        _activeScene = scene;
    }
    return ok ? YES : NO;
}

- (SnowSolarEvents *)solarEventsForDay:(NSInteger)day {
    std::lock_guard<std::mutex> guard(_lock);
    const auto e = snow::events(int(day));
    SnowSolarEvents *result = [[SnowSolarEvents alloc] init];
    result.riseSecond = e.rise;
    result.setSecond = e.set;
    result.firstLightSecond = e.first;
    result.lastLightSecond = e.last;
    result.morningSecond = e.morning;
    result.eveningSecond = e.evening;
    result.noonSecond = e.noon;
    return result;
}

- (NSInteger)demoSecondForDay:(NSInteger)day elapsedMs:(uint32_t)elapsedMs {
    std::lock_guard<std::mutex> guard(_lock);
    return gallery::demoSecond(int(day), elapsedMs);
}

- (uint32_t)demoCycleMs {
    return gallery::cycleMs;
}

- (void)setAnimateSun:(BOOL)enabled {
    std::lock_guard<std::mutex> guard(_lock);
    snow::animateSun = (enabled == YES);
}

- (CGPoint)advanceShownPose:(CGPoint)shown toward:(CGPoint)target returning:(BOOL)returning {
    snow::View next = board::advance(
        snow::View{float(shown.x), float(shown.y)},
        snow::View{float(target.x), float(target.y)},
        returning == YES
    );
    return CGPointMake(next.x, next.y);
}

+ (NSInteger)meteoIconForWMOCode:(NSInteger)wmoCode {
    switch (wmoCode) {
        case 0: case 1: return 0;
        case 2: return 1;
        case 3: return 2;
        case 45: case 48: return 8;
        case 51: case 53: case 55: case 61: case 63: case 65:
        case 80: case 81: case 82: return 3;
        case 56: case 57: case 66: case 67: return 11;
        case 71: case 73: case 75: case 77: case 85: case 86: return 4;
        case 95: case 97: return 9;
        case 96: case 99: return 10;
        default: return -1;
    }
}

- (nullable CGImageRef)renderFrameWithViewX:(float)vx
                                      viewY:(float)vy
                                       wind:(float)wind
                                        day:(NSInteger)day
                                lightSecond:(NSInteger)lightSecond
                                clockSecond:(NSInteger)clockSecond
                                 hudOpacity:(NSInteger)hudOpacity
                                    battery:(NSInteger)battery
                              externalPower:(BOOL)externalPower
                                       sync:(SnowTimeSync)sync
                                    weather:(nullable SnowWeatherSnapshot *)weather {
    std::lock_guard<std::mutex> guard(_lock);
    if (!_sceneLoaded) {
        return NULL;
    }

    const int kWidth = snow::Width;   // 480
    const int kHeight = snow::Height; // 480
    const int kStripW = 20;
    const int kTotalStrips = kWidth / kStripW; // 24

    const float clampedX = vx < -1.0f ? -1.0f : (vx > 1.0f ? 1.0f : vx);
    const float clampedY = vy < -1.0f ? -1.0f : (vy > 1.0f ? 1.0f : vy);
    const snow::View pose{clampedX, clampedY};

    const int safeLightSec = int(((lightSecond % 86400) + 86400) % 86400);
    const int safeClockSec = int(((clockSecond % 86400) + 86400) % 86400);
    const int clampedAlpha = hudOpacity < 0 ? 0 : (hudOpacity > 255 ? 255 : int(hudOpacity));

    snow::Panel panel{int(day), safeClockSec, toCppSync(sync), {}};
    panel.battery = int(battery);
    panel.external = (externalPower == YES);

    if (weather) {
        panel.weather.feed = toCppFeed(weather.feed);
        panel.weather.temp = int(weather.temp);
        panel.weather.humidity = int(weather.humidity);
        panel.weather.wind10 = int(weather.wind10);
        panel.weather.dir = int(weather.dir) & 7;
        panel.weather.icon = int(weather.icon);
        panel.weather.issued = int(weather.issued);
        panel.weather.meteo = (weather.meteo == YES);
        panel.weather.connected = (weather.connected == YES);
        panel.weather.fallback = (weather.fallback == YES);
        panel.weather.daylight = int(weather.daylight);

        if (weather.city.length > 0) {
            const char *utf8 = weather.city.UTF8String;
            if (utf8) {
                std::strncpy(panel.weather.city, utf8, sizeof(panel.weather.city) - 1);
                panel.weather.city[sizeof(panel.weather.city) - 1] = '\0';
            }
        }
    }

    snow::prepareLight(int(day), safeLightSec);
    snow::prepareView(pose, wind);
    if (clampedAlpha > 0) {
        snow::preparePanel(panel);
    }

    const CFIndex byteCount = CFIndex(kWidth) * CFIndex(kHeight) * CFIndex(sizeof(uint32_t));
    CFMutableDataRef pixelData = CFDataCreateMutable(kCFAllocatorDefault, byteCount);
    if (!pixelData) return NULL;
    CFDataSetLength(pixelData, byteCount);
    uint32_t *bgra = reinterpret_cast<uint32_t *>(CFDataGetMutableBytePtr(pixelData));

    // Split the 24 strips across 2 concurrent workers, matching SnowFrame's dual-worker architecture.
    dispatch_queue_t queue = dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0);
    dispatch_apply(2, queue, ^(size_t workerIndex) {
        snow::Pixel strip[kStripW * kHeight];
        const int startStrip = int(workerIndex) * (kTotalStrips / 2);
        const int endStrip = startStrip + (kTotalStrips / 2);
        const bool opaqueFooter = (clampedAlpha == 255);

        for (int s = startStrip; s < endStrip; ++s) {
            const int x0 = s * kStripW;
            snow::renderColumns(strip, x0, kStripW, pose, wind, true,
                                safeLightSec, int(day), nullptr, opaqueFooter);
            if (clampedAlpha > 0) {
                snow::paintPanel(strip, x0, kStripW, panel, clampedAlpha);
            }
            for (int r = 0; r < kHeight; ++r) {
                const snow::Pixel *srcRow = strip + r * kStripW;
                uint32_t *dstRow = bgra + r * kWidth + x0;
                for (int i = 0; i < kStripW; ++i) {
                    dstRow[i] = gRGB565ToBGRA[srcRow[i]];
                }
            }
        }
    });

    // Crop cleanly inside SnowFrame's recessed desktop shadow-box opening so
    // Apple Watch and iPhone display pure, edge-to-edge snow mountains with no inner frame box.
    const int kCropSide = 348;
    const int sx = int(std::lround(clampedX * 44.0f));
    const int sy = int(std::lround(clampedY * 44.0f));
    const int cropX = std::max(0, std::min(kWidth - kCropSide, 66 + sx));
    const int cropY = std::max(0, std::min(kHeight - kCropSide, 66 + sy));

    const CFIndex cropBytes = CFIndex(kCropSide) * CFIndex(kCropSide) * CFIndex(sizeof(uint32_t));
    CFMutableDataRef croppedData = CFDataCreateMutable(kCFAllocatorDefault, cropBytes);
    if (!croppedData) {
        CFRelease(pixelData);
        return NULL;
    }
    CFDataSetLength(croppedData, cropBytes);
    uint32_t *dst = reinterpret_cast<uint32_t *>(CFDataGetMutableBytePtr(croppedData));
    for (int r = 0; r < kCropSide; ++r) {
        std::memcpy(dst + r * kCropSide, bgra + (cropY + r) * kWidth + cropX, kCropSide * sizeof(uint32_t));
    }
    CFRelease(pixelData);

    CGDataProviderRef provider = CGDataProviderCreateWithCFData(croppedData);
    CFRelease(croppedData);
    if (!provider) return NULL;

    CGBitmapInfo bitmapInfo = kCGBitmapByteOrder32Little | kCGImageAlphaNoneSkipFirst;
    CGImageRef image = CGImageCreate(
        kCropSide,
        kCropSide,
        8,
        32,
        kCropSide * 4,
        _colorSpace,
        bitmapInfo,
        provider,
        NULL,
        true,
        kCGRenderingIntentDefault
    );
    CGDataProviderRelease(provider);
    return image;
}

@end
