import Foundation
import CoreGraphics
import CoreMotion
import simd

/// Drives SnowFrame's 37-layer parallax pose from Apple Watch / iPhone CoreMotion
/// with instant wrist-raise calibration and gentle auto-recentering when still.
final class SnowMotionTracker {
    private let motionManager = CMMotionManager()
    private let queue: OperationQueue = {
        let q = OperationQueue()
        q.name = "com.snowframe.motion"
        q.maxConcurrentOperationCount = 1
        q.qualityOfService = .userInteractive
        return q
    }()

    private let lock = NSLock()
    private var refGravity: SIMD3<Double>?
    private var targetPose: CGPoint = .zero
    private var manualPose: CGPoint?
    private var stillSeconds: Double = 0
    private var lastTimestamp: TimeInterval = 0
    private var isReturning: Bool = false

    var isEnabled: Bool = true {
        didSet {
            if !isEnabled {
                lock.lock()
                targetPose = .zero
                isReturning = true
                lock.unlock()
            }
        }
    }

    func start() {
        guard motionManager.isDeviceMotionAvailable, !motionManager.isDeviceMotionActive else { return }
        recenter()
        motionManager.deviceMotionUpdateInterval = 1.0 / 50.0
        motionManager.startDeviceMotionUpdates(to: queue) { [weak self] motion, _ in
            guard let self, let motion else { return }
            self.process(motion)
        }
    }

    func stop() {
        if motionManager.isDeviceMotionActive {
            motionManager.stopDeviceMotionUpdates()
        }
    }

    func recenter() {
        lock.lock()
        refGravity = nil
        stillSeconds = 0
        lastTimestamp = 0
        lock.unlock()
    }

    /// Touch drag override (used primarily on iPhone or simulator).
    func setManualDrag(x: CGFloat, y: CGFloat) {
        lock.lock()
        manualPose = CGPoint(
            x: max(-1.0, min(1.0, x)),
            y: max(-1.0, min(1.0, y))
        )
        isReturning = false
        lock.unlock()
    }

    func endManualDrag() {
        lock.lock()
        manualPose = nil
        refGravity = nil
        targetPose = .zero
        isReturning = true
        lock.unlock()
    }

    func currentTarget() -> (pose: CGPoint, returning: Bool) {
        lock.lock()
        defer { lock.unlock() }
        if let manual = manualPose {
            return (manual, false)
        }
        return (targetPose, isReturning)
    }

    private func process(_ motion: CMDeviceMotion) {
        guard isEnabled else { return }

        // CoreMotion gravity points downward; invert to obtain the device-frame "up" vector.
        let rawUp = SIMD3<Double>(-motion.gravity.x, -motion.gravity.y, -motion.gravity.z)
        let len = simd_length(rawUp)
        guard len > 0.25 else { return }
        let up = rawUp / len

        let rot = SIMD3<Double>(
            motion.rotationRate.x,
            motion.rotationRate.y,
            motion.rotationRate.z
        )
        let rotSpeed = simd_length(rot)

        lock.lock()
        defer { lock.unlock() }

        let dt: Double
        if lastTimestamp > 0 {
            dt = max(0.004, min(0.05, motion.timestamp - lastTimestamp))
        } else {
            dt = 0.02
        }
        lastTimestamp = motion.timestamp

        guard var ref = refGravity else {
            refGravity = up
            targetPose = .zero
            isReturning = false
            return
        }

        // Compute tangent-plane displacement from the neutral wrist/hand orientation.
        let delta = up - ref

        // Right axis = screen +X projected orthogonal to ref;
        // Up axis = cross(ref, right) so forward/back wrist pitch maps cleanly to vertical parallax.
        let screenRight = SIMD3<Double>(1, 0, 0)
        var rightBasis = screenRight - ref * simd_dot(screenRight, ref)
        if simd_length_squared(rightBasis) < 1e-4 {
            rightBasis = SIMD3<Double>(0, 1, 0)
        } else {
            rightBasis = simd_normalize(rightBasis)
        }
        let pitchBasis = simd_normalize(simd_cross(ref, rightBasis))

        // Match SnowFrame's ~18 deg horizontal and ~14 deg vertical full-travel tilt range.
        let rawX = simd_dot(delta, rightBasis) / 0.309
        let rawY = simd_dot(delta, pitchBasis) / 0.242

        let deadzone = 0.02
        let filteredX = applyDeadzone(rawX, dead: deadzone)
        let filteredY = applyDeadzone(rawY, dead: deadzone)

        // When the wrist/device settles still for >0.35s, gently drift reference back to center
        // (SnowFrame's signature "put it down, perspective eases back to center").
        if rotSpeed < 0.14 {
            stillSeconds += dt
            if stillSeconds > 0.35 {
                let recenterRate = min(1.0, dt * 1.45)
                ref = simd_normalize(ref + (up - ref) * recenterRate)
                refGravity = ref
                isReturning = true
            }
        } else {
            stillSeconds = 0
            isReturning = false
        }

        let clampedX = max(-1.0, min(1.0, filteredX))
        let clampedY = max(-1.0, min(1.0, filteredY))
        targetPose = CGPoint(x: clampedX, y: clampedY)
    }

    private func applyDeadzone(_ value: Double, dead: Double) -> Double {
        if abs(value) <= dead { return 0 }
        let sign = value >= 0 ? 1.0 : -1.0
        return sign * (abs(value) - dead) / (1.0 - dead)
    }
}
