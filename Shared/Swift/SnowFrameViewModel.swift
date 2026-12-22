import Foundation
import CoreGraphics
import Combine
import SwiftUI
#if os(iOS)
import UIKit
#elseif os(watchOS)
import WatchKit
#endif

@MainActor
final class SnowFrameViewModel: ObservableObject {
    @Published var scene: SnowMountainScene = .meili
    @Published var renderedImage: CGImage?
    @Published var isDemoMode: Bool = false
    @Published var isManualTime: Bool = false
    /// Minutes since midnight (0...1439) for Digital Crown / iOS slider scrubbing.
    @Published var crownMinute: Double = 7 * 60 + 30
    /// Persisted preference: when true, raising the wrist / opening app shows HUD by default;
    /// when false, raising the wrist shows pure snow mountains (tap to peek HUD temporarily).
    @Published var showHUDOnRaise: Bool = false
    @Published var isHUDVisible: Bool = false
    @Published var isGyroEnabled: Bool = true
    @Published var solarEvents: SnowSolarEvents?
    @Published var weatherSummary: String = "获取天气中…"
    @Published var currentLightSecond: Int = 17 * 3600 + 33 * 60

    // Structured native HUD fields (rendered cleanly in SwiftUI without rounded-corner clipping)
    @Published var hudClockTime: String = "--:--"
    @Published var hudDateLabel: String = ""
    @Published var hudBatteryPercent: Int = -1
    @Published var hudExternalPower: Bool = false
    @Published var hudCity: String = "杭州"
    @Published var hudTempText: String = "--°"
    @Published var hudConditionText: String = "获取天气"
    @Published var hudWeatherSymbol: String = "cloud.sun.fill"
    @Published var hudWindText: String = "-- m/s"
    @Published var hudHumidityText: String = "湿度 --%"
    @Published var hudWeatherSource: String = "Open-Meteo"

    private let renderer = SnowRenderer.shared()
    private let motion = SnowMotionTracker()
    private let renderQueue = DispatchQueue(label: "com.snowframe.render", qos: .userInteractive)

    private var timer: DispatchSourceTimer?
    private var isRenderingFrame = false
    private var isActive = false
    private var applyingRemoteSync = false

    // Render loop state
    private var shownPose: CGPoint = .zero
    private var windPhase: Float = 0
    private var demoStartTime: CFTimeInterval = 0
    private var lastFrameTime: CFTimeInterval = 0

    // HUD auto-hide timer (replicates SnowFrame's 12s auto-hide)
    private var hudOpenedAt: CFTimeInterval = 0
    private let hudLifetime: CFTimeInterval = 12.0

    private var weatherSnapshot: SnowWeatherSnapshot?
    private var lastWeatherRefresh: Date = .distantPast

    private let hudOnRaiseKey = "snowframe.hud.onRaise.v1"

    init() {
        #if os(iOS)
        UIDevice.current.isBatteryMonitoringEnabled = true
        #elseif os(watchOS)
        WKInterfaceDevice.current().isBatteryMonitoringEnabled = true
        #endif

        let savedHUDOnRaise = UserDefaults.standard.bool(forKey: hudOnRaiseKey)
        showHUDOnRaise = savedHUDOnRaise
        isHUDVisible = savedHUDOnRaise

        if let cached = SnowWeatherService.shared.loadCached() {
            applyWeather(cached, isCached: true, connected: false)
        }

        // Default to current China Standard Time minute for the crown baseline.
        let (_, clockSec) = Self.chinaDateTime()
        crownMinute = Double(clockSec / 60)
        currentLightSecond = clockSec

        setupWatchSyncCallbacks()
        loadSelectedScene(pushSync: false)
    }

    func onAppear() {
        isActive = true
        if isGyroEnabled {
            motion.start()
        }
        startRenderLoop()
        refreshWeatherIfNeeded(force: false)
    }

    func onDisappear() {
        isActive = false
        stopRenderLoop()
        motion.stop()
    }

    func handleScenePhase(_ phase: ScenePhase) {
        switch phase {
        case .active:
            // Apply the user's wrist-raise HUD preference every time the watch wakes up.
            isHUDVisible = showHUDOnRaise
            if isHUDVisible {
                hudOpenedAt = CFAbsoluteTimeGetCurrent()
            }
            onAppear()
        case .inactive, .background:
            onDisappear()
        @unknown default:
            break
        }
    }

    // MARK: - User Actions

    func selectScene(_ newScene: SnowMountainScene, pushSync: Bool = true) {
        guard scene != newScene || renderedImage == nil else { return }
        scene = newScene
        loadSelectedScene(pushSync: pushSync)
    }

    func nextScene() {
        selectScene(scene.next())
    }

    func previousScene() {
        selectScene(scene.previous())
    }

    func toggleHUD() {
        let now = CFAbsoluteTimeGetCurrent()
        if isHUDVisible {
            isHUDVisible = false
        } else {
            isHUDVisible = true
            hudOpenedAt = now
        }
    }

    func setShowHUDOnRaise(_ enabled: Bool, pushSync: Bool = true) {
        showHUDOnRaise = enabled
        UserDefaults.standard.set(enabled, forKey: hudOnRaiseKey)
        isHUDVisible = enabled
        if enabled {
            hudOpenedAt = CFAbsoluteTimeGetCurrent()
        }
        if pushSync { pushCurrentSyncState() }
    }

    func toggleDemoMode(pushSync: Bool = true) {
        isDemoMode.toggle()
        if isDemoMode {
            isManualTime = false
            demoStartTime = CFAbsoluteTimeGetCurrent()
            renderer.setAnimateSun(true)
        } else {
            renderer.setAnimateSun(false)
        }
        if pushSync { pushCurrentSyncState() }
    }

    func setManualMinute(_ minute: Double, pushSync: Bool = false) {
        let wrapped = minute.truncatingRemainder(dividingBy: 1440)
        let normalized = wrapped < 0 ? wrapped + 1440 : wrapped
        crownMinute = normalized
        isManualTime = true
        if isDemoMode {
            isDemoMode = false
            renderer.setAnimateSun(false)
        }
        if pushSync { pushCurrentSyncState() }
    }

    func jumpToSolarPreset(_ second: Int, pushSync: Bool = true) {
        let minute = Double(((second % 86400) + 86400) % 86400) / 60.0
        setManualMinute(minute, pushSync: pushSync)
    }

    func resetToRealTime(pushSync: Bool = true) {
        isManualTime = false
        isDemoMode = false
        renderer.setAnimateSun(false)
        let (_, clockSec) = Self.chinaDateTime()
        crownMinute = Double(clockSec / 60)
        if pushSync { pushCurrentSyncState() }
    }

    func toggleGyro() {
        isGyroEnabled.toggle()
        motion.isEnabled = isGyroEnabled
        if isGyroEnabled {
            motion.start()
        } else {
            motion.stop()
        }
    }

    func recenterMotion() {
        motion.recenter()
    }

    func updateManualDrag(x: CGFloat, y: CGFloat) {
        motion.setManualDrag(x: x, y: y)
    }

    func endManualDrag() {
        motion.endManualDrag()
    }

    func refreshWeatherIfNeeded(force: Bool) {
        let interval = Date().timeIntervalSince(lastWeatherRefresh)
        guard force || interval > 20 * 60 else { return }
        lastWeatherRefresh = Date()

        Task {
            if let fresh = await SnowWeatherService.shared.fetchLatest() {
                await MainActor.run {
                    self.applyWeather(fresh, isCached: false, connected: true)
                    WatchSyncManager.shared.pushWeather(fresh)
                }
            }
        }
    }

    var formattedLightTime: String {
        let sec = ((currentLightSecond % 86400) + 86400) % 86400
        let h = sec / 3600
        let m = (sec % 3600) / 60
        return String(format: "%02d:%02d", h, m)
    }

    var lightPhaseLabel: String {
        if isDemoMode { return "30秒昼夜演示" }
        if isManualTime { return "手动日照" }
        return "实时日照"
    }

    // MARK: - Private Setup & Sync

    private func loadSelectedScene(pushSync: Bool) {
        let targetScene = scene
        renderQueue.async { [weak self] in
            guard let self else { return }
            let ok = self.renderer.selectScene(targetScene.bridgeID, from: .main)
            let (day, _) = Self.chinaDateTime()
            let events = ok ? self.renderer.solarEvents(forDay: day) : nil
            DispatchQueue.main.async {
                self.solarEvents = events
                if pushSync && !self.applyingRemoteSync {
                    self.pushCurrentSyncState()
                }
            }
        }
    }

    private func setupWatchSyncCallbacks() {
        WatchSyncManager.shared.onReceiveRemoteState = { [weak self] state in
            guard let self else { return }
            self.applyingRemoteSync = true
            defer { self.applyingRemoteSync = false }

            if self.scene != state.scene {
                self.selectScene(state.scene, pushSync: false)
            }
            if self.showHUDOnRaise != state.showHUDOnRaise {
                self.setShowHUDOnRaise(state.showHUDOnRaise, pushSync: false)
            }
            if state.isDemoMode {
                if !self.isDemoMode {
                    self.toggleDemoMode(pushSync: false)
                }
            } else if let manual = state.manualMinute {
                self.setManualMinute(manual, pushSync: false)
            } else {
                self.resetToRealTime(pushSync: false)
            }
        }

        WatchSyncManager.shared.onReceiveRemoteWeather = { [weak self] payload in
            self?.applyWeather(payload, isCached: false, connected: true)
        }
    }

    private func pushCurrentSyncState() {
        let state = SnowSyncState(
            scene: scene,
            isDemoMode: isDemoMode,
            manualMinute: isManualTime ? crownMinute : nil,
            showHUDOnRaise: showHUDOnRaise
        )
        WatchSyncManager.shared.pushState(state)
    }

    private func applyWeather(_ payload: CachedWeatherPayload, isCached: Bool, connected: Bool) {
        weatherSnapshot = payload.toSnapshot(isCached: isCached, connected: connected)
        let cityLabel = payload.city.isEmpty ? "杭州" : payload.city
        weatherSummary = "\(cityLabel) \(payload.temp)°C · 湿度\(payload.humidity)%"

        let conditionNames = ["晴", "多云", "阴", "雨", "雪", "雨夹雪", "晴", "多云", "雾", "雷雨", "冰雹", "冻雨"]
        let symbolsDay = [
            "sun.max.fill", "cloud.sun.fill", "cloud.fill", "cloud.rain.fill",
            "cloud.snow.fill", "cloud.sleet.fill", "moon.stars.fill", "cloud.fill",
            "cloud.fog.fill", "cloud.bolt.rain.fill", "cloud.hail.fill", "cloud.sleet.fill"
        ]
        let dirs = ["北", "东北", "东", "东南", "南", "西南", "西", "西北"]

        let idx = (payload.icon >= 0 && payload.icon < conditionNames.count) ? payload.icon : 1
        let isNightClear = (idx == 0 && payload.daylight == 0)
        hudCity = cityLabel
        hudTempText = "\(payload.temp)°"
        hudConditionText = conditionNames[idx]
        hudWeatherSymbol = isNightClear ? "moon.stars.fill" : symbolsDay[idx]
        if payload.wind10 > 0 {
            let tenths = payload.wind10
            hudWindText = "\(dirs[payload.dir & 7])风 \(tenths / 10).\(tenths % 10) m/s"
        } else {
            hudWindText = "0.0 m/s"
        }
        hudHumidityText = "湿度 \(payload.humidity)%"
        hudWeatherSource = isCached ? "Open-Meteo 缓存" : "Open-Meteo"
    }

    // MARK: - Render Loop

    private func startRenderLoop() {
        guard timer == nil else { return }
        lastFrameTime = CFAbsoluteTimeGetCurrent()

        #if os(watchOS)
        let intervalMs = 33 // ~30 FPS on Apple Watch for silky parallax + great battery life
        #else
        let intervalMs = 16 // ~60 FPS on iPhone
        #endif

        let t = DispatchSource.makeTimerSource(queue: .main)
        t.schedule(deadline: .now(), repeating: .milliseconds(intervalMs), leeway: .milliseconds(4))
        t.setEventHandler { [weak self] in
            self?.tick()
        }
        t.resume()
        timer = t
    }

    private func stopRenderLoop() {
        timer?.cancel()
        timer = nil
    }

    private func tick() {
        guard isActive, !isRenderingFrame else { return }

        let now = CFAbsoluteTimeGetCurrent()
        let dt = max(0.008, min(0.05, now - lastFrameTime))
        lastFrameTime = now

        // Auto-hide temporary peek HUD after 12 seconds ONLY when 'Show HUD on Raise' is OFF.
        // When 'Show HUD on Raise' is ON, the HUD stays persistently visible like a watch face.
        if !showHUDOnRaise && isHUDVisible && (now - hudOpenedAt >= hudLifetime) {
            isHUDVisible = false
        }

        // Advance cloud drift using SnowFrame's gentle oscillating wind curve [-1, 1].
        let windPeriod: Double = isDemoMode ? 12.0 : 32.0
        windPhase = Float(sin(now * .pi / windPeriod))

        // Smooth motion pose using SnowFrame's original velocity-limited advance().
        let (targetPose, returning) = motion.currentTarget()
        shownPose = renderer.advanceShownPose(shownPose, toward: targetPose, returning: returning)

        let (day, clockSec) = Self.chinaDateTime()
        let lightSec: Int
        if isDemoMode {
            let elapsedMs = UInt32(max(0, (now - demoStartTime) * 1000.0))
            lightSec = renderer.demoSecond(forDay: day, elapsedMs: elapsedMs)
        } else if isManualTime {
            lightSec = Int((crownMinute * 60.0).rounded()) % 86400
        } else {
            lightSec = clockSec
        }
        currentLightSecond = lightSec

        let (batteryPct, externalPower) = Self.deviceBattery()
        hudClockTime = String(format: "%02d:%02d", clockSec / 3600, (clockSec % 3600) / 60)
        hudDateLabel = Self.formattedChineseDate()
        hudBatteryPercent = batteryPct
        hudExternalPower = externalPower

        let pose = shownPose
        let wind = windPhase
        let weather = weatherSnapshot

        isRenderingFrame = true
        renderQueue.async { [weak self] in
            guard let self else { return }
            // Render pure borderless snow mountain (HUD is rendered natively in SwiftUI for zero clipping).
            let image = self.renderer.renderFrame(
                withViewX: Float(pose.x),
                viewY: Float(pose.y),
                wind: wind,
                day: day,
                lightSecond: lightSec,
                clockSecond: clockSec,
                hudOpacity: 0,
                battery: batteryPct,
                externalPower: externalPower,
                sync: .online,
                weather: weather
            )
            DispatchQueue.main.async {
                self.isRenderingFrame = false
                if let image {
                    self.renderedImage = image
                }
            }
        }
    }

    // MARK: - Helpers

    /// China Standard Time (UTC+8) days since 1970-01-01 and seconds since midnight.
    static func chinaDateTime(for date: Date = Date()) -> (day: Int, second: Int) {
        let local = Int64(date.timeIntervalSince1970) + 8 * 3600
        let day = Int(local / 86400)
        let sec = Int(((local % 86400) + 86400) % 86400)
        return (day, sec)
    }

    static func formattedChineseDate(for date: Date = Date()) -> String {
        var cal = Calendar(identifier: .gregorian)
        cal.timeZone = TimeZone(secondsFromGMT: 8 * 3600) ?? .current
        let comp = cal.dateComponents([.month, .day, .weekday], from: date)
        let weekdays = ["", "周日", "周一", "周二", "周三", "周四", "周五", "周六"]
        let w = (comp.weekday ?? 1)
        let wStr = (w >= 1 && w < weekdays.count) ? weekdays[w] : ""
        return "\(comp.month ?? 1)月\(comp.day ?? 1)日 \(wStr)"
    }

    private static func deviceBattery() -> (percent: Int, external: Bool) {
        #if os(iOS)
        let level = UIDevice.current.batteryLevel
        let state = UIDevice.current.batteryState
        let pct = level >= 0 ? Int((level * 100.0).rounded()) : -1
        let ext = (state == .charging || state == .full)
        return (pct, ext)
        #elseif os(watchOS)
        let device = WKInterfaceDevice.current()
        let level = device.batteryLevel
        let state = device.batteryState
        let pct = level >= 0 ? Int((level * 100.0).rounded()) : -1
        let ext = (state == .charging || state == .full)
        return (pct, ext)
        #else
        return (-1, false)
        #endif
    }
}
