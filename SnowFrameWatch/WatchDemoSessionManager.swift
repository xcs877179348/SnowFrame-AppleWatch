#if os(watchOS)
import Foundation
import WatchKit
import Combine

/// Manages a watchOS WKExtendedRuntimeSession (mindfulness background mode)
/// so the watch stays on SnowFrame without returning to the system watch face during hand-held demos.
final class WatchDemoSessionManager: NSObject, ObservableObject, WKExtendedRuntimeSessionDelegate {
    static let shared = WatchDemoSessionManager()

    @Published private(set) var isRunning: Bool = false
    @Published private(set) var statusText: String = "未开启"

    private var session: WKExtendedRuntimeSession?

    private override init() {
        super.init()
    }

    func toggle() {
        if isRunning {
            stop()
        } else {
            start()
        }
    }

    func start() {
        if let existing = session, existing.state == .running || existing.state == .scheduled {
            isRunning = true
            return
        }
        let newSession = WKExtendedRuntimeSession()
        newSession.delegate = self
        session = newSession
        newSession.start()
        DispatchQueue.main.async {
            self.isRunning = true
            self.statusText = "演示常驻中"
        }
    }

    func stop() {
        session?.invalidate()
        session = nil
        DispatchQueue.main.async {
            self.isRunning = false
            self.statusText = "未开启"
        }
    }

    func extendedRuntimeSessionDidStart(_ extendedRuntimeSession: WKExtendedRuntimeSession) {
        DispatchQueue.main.async {
            self.isRunning = true
            self.statusText = "演示常驻中"
        }
    }

    func extendedRuntimeSessionWillExpire(_ extendedRuntimeSession: WKExtendedRuntimeSession) {
        DispatchQueue.main.async {
            self.isRunning = false
            self.statusText = "会话已到期"
        }
    }

    func extendedRuntimeSession(
        _ extendedRuntimeSession: WKExtendedRuntimeSession,
        didInvalidateWith reason: WKExtendedRuntimeSessionInvalidationReason,
        error: Error?
    ) {
        DispatchQueue.main.async {
            if self.session === extendedRuntimeSession {
                self.session = nil
            }
            self.isRunning = false
            self.statusText = (error != nil) ? "已停止" : "未开启"
        }
    }
}
#endif
