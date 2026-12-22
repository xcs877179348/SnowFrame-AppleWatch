import Foundation
import WatchConnectivity
import Combine

struct SnowSyncState: Equatable {
    var scene: SnowMountainScene
    var isDemoMode: Bool
    var manualMinute: Double?
    var showHUDOnRaise: Bool
}

/// Keeps iPhone Companion App and Apple Watch App synchronized via WatchConnectivity.
final class WatchSyncManager: NSObject, ObservableObject {
    static let shared = WatchSyncManager()

    @Published private(set) var isReachable: Bool = false
    @Published private(set) var isPaired: Bool = false
    @Published private(set) var isWatchAppInstalled: Bool = false
    @Published private(set) var lastSyncDate: Date?

    var onReceiveRemoteState: ((SnowSyncState) -> Void)?
    var onReceiveRemoteWeather: ((CachedWeatherPayload) -> Void)?

    private override init() {
        super.init()
        if WCSession.isSupported() {
            let session = WCSession.default
            session.delegate = self
            session.activate()
        }
    }

    func pushState(_ state: SnowSyncState) {
        guard WCSession.isSupported() else { return }
        let session = WCSession.default
        guard session.activationState == .activated else { return }

        var payload: [String: Any] = [
            "scene": state.scene.rawValue,
            "demo": state.isDemoMode,
            "hudOnRaise": state.showHUDOnRaise,
            "ts": Date().timeIntervalSince1970
        ]
        if let manual = state.manualMinute {
            payload["manualMinute"] = manual
        } else {
            payload["manualMinute"] = -1.0
        }

        // Persist latest state via ApplicationContext so inactive counterpart catches up automatically.
        try? session.updateApplicationContext(payload)

        // If counterpart is open right now, send instant live message.
        if session.isReachable {
            session.sendMessage(payload, replyHandler: nil, errorHandler: nil)
        }

        DispatchQueue.main.async {
            self.lastSyncDate = Date()
        }
    }

    func pushWeather(_ weather: CachedWeatherPayload) {
        guard WCSession.isSupported() else { return }
        let session = WCSession.default
        guard session.activationState == .activated,
              let data = try? JSONEncoder().encode(weather) else { return }

        let payload: [String: Any] = ["weatherBlob": data]
        if session.isReachable {
            session.sendMessage(payload, replyHandler: nil, errorHandler: nil)
        } else {
            session.transferUserInfo(payload)
        }
    }

    private func handleIncoming(_ payload: [String: Any]) {
        if let weatherData = payload["weatherBlob"] as? Data,
           let decoded = try? JSONDecoder().decode(CachedWeatherPayload.self, from: weatherData) {
            SnowWeatherService.shared.saveCached(decoded)
            DispatchQueue.main.async {
                self.onReceiveRemoteWeather?(decoded)
                self.lastSyncDate = Date()
            }
        }

        if let sceneRaw = payload["scene"] as? Int,
           let scene = SnowMountainScene(rawValue: sceneRaw) {
            let demo = (payload["demo"] as? Bool) ?? false
            let manualRaw = (payload["manualMinute"] as? Double) ?? -1.0
            let hudOnRaise = (payload["hudOnRaise"] as? Bool) ?? UserDefaults.standard.bool(forKey: "snowframe.hud.onRaise.v1")
            let state = SnowSyncState(
                scene: scene,
                isDemoMode: demo,
                manualMinute: manualRaw >= 0 ? manualRaw : nil,
                showHUDOnRaise: hudOnRaise
            )
            DispatchQueue.main.async {
                self.onReceiveRemoteState?(state)
                self.lastSyncDate = Date()
            }
        }
    }

    private func refreshFlags(_ session: WCSession) {
        DispatchQueue.main.async {
            self.isReachable = session.isReachable
            #if os(iOS)
            self.isPaired = session.isPaired
            self.isWatchAppInstalled = session.isWatchAppInstalled
            #else
            self.isPaired = true
            self.isWatchAppInstalled = true
            #endif
        }
    }
}

extension WatchSyncManager: WCSessionDelegate {
    func session(_ session: WCSession, activationDidCompleteWith activationState: WCSessionActivationState, error: Error?) {
        refreshFlags(session)
        let ctx = session.receivedApplicationContext
        if !ctx.isEmpty {
            handleIncoming(ctx)
        }
    }

    func sessionReachabilityDidChange(_ session: WCSession) {
        refreshFlags(session)
    }

    func session(_ session: WCSession, didReceiveMessage message: [String: Any]) {
        handleIncoming(message)
    }

    func session(_ session: WCSession, didReceiveApplicationContext applicationContext: [String: Any]) {
        handleIncoming(applicationContext)
    }

    func session(_ session: WCSession, didReceiveUserInfo userInfo: [String: Any] = [:]) {
        handleIncoming(userInfo)
    }

    #if os(iOS)
    func sessionDidBecomeInactive(_ session: WCSession) {}
    func sessionDidDeactivate(_ session: WCSession) {
        session.activate()
    }
    func sessionWatchStateDidChange(_ session: WCSession) {
        refreshFlags(session)
    }
    #endif
}
