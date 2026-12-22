import Foundation

struct CachedWeatherPayload: Codable, Equatable {
    var temp: Int
    var humidity: Int
    var wind10: Int
    var dir: Int
    var icon: Int
    var issued: Int
    var daylight: Int
    var city: String
    var fallback: Bool
    var fetchedAt: TimeInterval

    func toSnapshot(isCached: Bool, connected: Bool) -> SnowWeatherSnapshot {
        let snap = SnowWeatherSnapshot()
        snap.feed = isCached ? .cached : .forecast
        snap.temp = temp
        snap.humidity = humidity
        snap.wind10 = wind10
        snap.dir = dir
        snap.icon = icon
        snap.issued = issued
        snap.meteo = true
        snap.connected = connected
        snap.fallback = fallback
        snap.daylight = daylight
        snap.city = city
        return snap
    }
}

final class SnowWeatherService {
    static let shared = SnowWeatherService()

    private let cacheKey = "snowframe.weather.cache.v1"
    private let session: URLSession

    private init() {
        let config = URLSessionConfiguration.default
        config.timeoutIntervalForRequest = 8
        config.timeoutIntervalForResource = 12
        self.session = URLSession(configuration: config)
    }

    func loadCached() -> CachedWeatherPayload? {
        guard let data = UserDefaults.standard.data(forKey: cacheKey),
              let payload = try? JSONDecoder().decode(CachedWeatherPayload.self, from: data) else {
            return nil
        }
        return payload
    }

    func saveCached(_ payload: CachedWeatherPayload) {
        if let data = try? JSONEncoder().encode(payload) {
            UserDefaults.standard.set(data, forKey: cacheKey)
        }
    }

    func fetchLatest() async -> CachedWeatherPayload? {
        // 1. Estimate city via ipwho.is (matching upstream SnowFrame), fallback to Hangzhou.
        var lat = 30.2741
        var lon = 120.1551
        var city = ""
        var fallback = true

        if let geoURL = URL(string: "https://ipwho.is/?fields=success,city,latitude,longitude") {
            if let (data, _) = try? await session.data(from: geoURL),
               let json = try? JSONSerialization.jsonObject(with: data) as? [String: Any],
               let success = json["success"] as? Bool, success,
               let parsedLat = json["latitude"] as? Double,
               let parsedLon = json["longitude"] as? Double {
                lat = parsedLat
                lon = parsedLon
                if let parsedCity = json["city"] as? String, !parsedCity.isEmpty {
                    city = String(parsedCity.prefix(28))
                }
                fallback = false
            }
        }

        // 2. Query Open-Meteo current conditions (no API key required).
        let urlString = String(
            format: "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f&current=temperature_2m,relative_humidity_2m,wind_speed_10m,wind_direction_10m,is_day,weather_code&wind_speed_unit=ms&timeformat=unixtime",
            lat, lon
        )
        guard let weatherURL = URL(string: urlString),
              let (data, _) = try? await session.data(from: weatherURL),
              let root = try? JSONSerialization.jsonObject(with: data) as? [String: Any],
              let current = root["current"] as? [String: Any] else {
            return nil
        }

        guard let unixTime = (current["time"] as? NSNumber)?.doubleValue,
              let tempVal = (current["temperature_2m"] as? NSNumber)?.doubleValue,
              let humidityVal = (current["relative_humidity_2m"] as? NSNumber)?.doubleValue,
              let windVal = (current["wind_speed_10m"] as? NSNumber)?.doubleValue,
              let dirVal = (current["wind_direction_10m"] as? NSNumber)?.doubleValue,
              let isDayVal = (current["is_day"] as? NSNumber)?.intValue,
              let codeVal = (current["weather_code"] as? NSNumber)?.intValue else {
            return nil
        }

        let icon = SnowRenderer.meteoIcon(forWMOCode: codeVal)
        guard icon >= 0 else { return nil }

        let validSec = Int64(unixTime)
        let issuedMinute = Int(((validSec / 60) + 480) % 1440)
        let wind10 = max(0, Int((windVal * 10.0).rounded()))
        let dirIndex = wind10 > 0 ? (Int((dirVal + 22.5) / 45.0) & 7) : 0

        let payload = CachedWeatherPayload(
            temp: Int(tempVal.rounded()),
            humidity: min(100, max(0, Int(humidityVal.rounded()))),
            wind10: wind10,
            dir: dirIndex,
            icon: icon,
            issued: issuedMinute >= 0 ? issuedMinute : (issuedMinute + 1440),
            daylight: isDayVal,
            city: city,
            fallback: fallback,
            fetchedAt: Date().timeIntervalSince1970
        )
        saveCached(payload)
        return payload
    }
}
