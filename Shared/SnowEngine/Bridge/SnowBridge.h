#pragma once

#import <Foundation/Foundation.h>
#import <CoreGraphics/CoreGraphics.h>

NS_ASSUME_NONNULL_BEGIN

typedef NS_ENUM(NSInteger, SnowSceneID) {
    SnowSceneMeili = 0,
    SnowSceneGonggaClose = 1,
    SnowSceneGonggaWide = 2
};

typedef NS_ENUM(NSInteger, SnowWeatherFeed) {
    SnowWeatherFeedDemo = 0,
    SnowWeatherFeedForecast = 1,
    SnowWeatherFeedTrial = 2,
    SnowWeatherFeedCached = 3,
    SnowWeatherFeedMissing = 4
};

typedef NS_ENUM(NSInteger, SnowTimeSync) {
    SnowTimeSyncLocal = 0,
    SnowTimeSyncOnline = 1,
    SnowTimeSyncWaiting = 2,
    SnowTimeSyncHold = 3
};

@interface SnowWeatherSnapshot : NSObject
@property (nonatomic, assign) SnowWeatherFeed feed;
@property (nonatomic, assign) NSInteger temp;
@property (nonatomic, assign) NSInteger humidity;
@property (nonatomic, assign) NSInteger wind10;
@property (nonatomic, assign) NSInteger dir;
@property (nonatomic, assign) NSInteger icon;
@property (nonatomic, assign) NSInteger issued;
@property (nonatomic, assign) BOOL meteo;
@property (nonatomic, assign) BOOL connected;
@property (nonatomic, assign) BOOL fallback;
@property (nonatomic, assign) NSInteger daylight;
@property (nonatomic, copy) NSString *city;
@end

@interface SnowSolarEvents : NSObject
@property (nonatomic, assign) NSInteger riseSecond;
@property (nonatomic, assign) NSInteger setSecond;
@property (nonatomic, assign) NSInteger firstLightSecond;
@property (nonatomic, assign) NSInteger lastLightSecond;
@property (nonatomic, assign) NSInteger morningSecond;
@property (nonatomic, assign) NSInteger eveningSecond;
@property (nonatomic, assign) NSInteger noonSecond;
@end

@interface SnowRenderer : NSObject

+ (instancetype)shared NS_SWIFT_NAME(shared());

/// Load and select one of the three bundled mountain packs (Meili / Gongga Close / Gongga Wide).
- (BOOL)selectScene:(SnowSceneID)scene fromBundle:(NSBundle *)bundle
    NS_SWIFT_NAME(selectScene(_:from:));

/// Query solar milestones (alpenglow first/last light, sunrise, noon, sunset) for the active mountain.
- (SnowSolarEvents *)solarEventsForDay:(NSInteger)day
    NS_SWIFT_NAME(solarEvents(forDay:));

/// Compute the 30-second accelerated solar cycle timestamp (seconds since midnight).
- (NSInteger)demoSecondForDay:(NSInteger)day elapsedMs:(uint32_t)elapsedMs
    NS_SWIFT_NAME(demoSecond(forDay:elapsedMs:));

/// Period of the demo cycle in milliseconds (30000 ms).
- (uint32_t)demoCycleMs;

/// Enable smoother continuous sun interpolation during accelerated day-cycle playback.
- (void)setAnimateSun:(BOOL)enabled
    NS_SWIFT_NAME(setAnimateSun(_:));

/// Apply SnowFrame's original velocity-limited parallax smoothing.
- (CGPoint)advanceShownPose:(CGPoint)shown toward:(CGPoint)target returning:(BOOL)returning
    NS_SWIFT_NAME(advanceShownPose(_:toward:returning:));

/// Map Open-Meteo WMO weather_code into SnowFrame's built-in icon index (-1 if unsupported).
+ (NSInteger)meteoIconForWMOCode:(NSInteger)wmoCode
    NS_SWIFT_NAME(meteoIcon(forWMOCode:));

/// Render a full 480x480 frame using SnowFrame's exact C++ multi-plane parallax and lighting engine.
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
                                    weather:(nullable SnowWeatherSnapshot *)weather
    CF_RETURNS_RETAINED
    NS_SWIFT_NAME(renderFrame(withViewX:viewY:wind:day:lightSecond:clockSecond:hudOpacity:battery:externalPower:sync:weather:));

@end

NS_ASSUME_NONNULL_END
