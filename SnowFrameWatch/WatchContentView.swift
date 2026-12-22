import SwiftUI
import WatchKit

struct WatchContentView: View {
    @ObservedObject var viewModel: SnowFrameViewModel
    @ObservedObject private var demoSession = WatchDemoSessionManager.shared
    @Environment(\.isLuminanceReduced) private var isLuminanceReduced

    @State private var crownValue: Double = 450
    @State private var crownIdleTask: Task<Void, Never>?
    @State private var showCrownBadge: Bool = false
    @State private var showSceneToast: Bool = false
    @State private var sceneToastTask: Task<Void, Never>?
    @State private var showControlSheet: Bool = false
    @State private var ignoreNextCrownChange: Bool = true

    var body: some View {
        ZStack {
            Color.black.ignoresSafeArea()

            // Full-bleed native SnowFrame C++ mountain render
            if let cgImage = viewModel.renderedImage {
                Image(decorative: cgImage, scale: 1.0)
                    .resizable()
                    .interpolation(.medium)
                    .aspectRatio(contentMode: .fill)
                    .opacity(isLuminanceReduced ? 0.72 : 1.0)
                    .ignoresSafeArea()
            } else {
                VStack(spacing: 8) {
                    ProgressView()
                        .tint(Color(red: 1.0, green: 0.83, blue: 0.63))
                    Text("加载雪山…")
                        .font(.caption2)
                        .foregroundStyle(.secondary)
                }
            }

            // Always-On Display (reduced luminance) minimal live clock updated every minute by watchOS
            if isLuminanceReduced && !viewModel.isHUDVisible {
                TimelineView(.everyMinute) { context in
                    let (_, sec) = SnowFrameViewModel.chinaDateTime(for: context.date)
                    let timeStr = String(format: "%02d:%02d", sec / 3600, (sec % 3600) / 60)
                    VStack {
                        HStack {
                            Text(timeStr)
                                .font(.system(size: 24, weight: .medium, design: .rounded).monospacedDigit())
                                .foregroundStyle(.white.opacity(0.85))
                            Spacer()
                        }
                        .padding(.horizontal, 14)
                        .padding(.top, 12)
                        Spacer()
                    }
                }
                .allowsHitTesting(false)
            }

            // Native Apple Watch safe-area HUD (crisp vector typography, live minute tick in Always-On mode)
            if viewModel.isHUDVisible {
                TimelineView(.everyMinute) { context in
                    let (_, sec) = SnowFrameViewModel.chinaDateTime(for: context.date)
                    let liveClock = isLuminanceReduced
                        ? String(format: "%02d:%02d", sec / 3600, (sec % 3600) / 60)
                        : viewModel.hudClockTime
                    let liveDate = isLuminanceReduced
                        ? SnowFrameViewModel.formattedChineseDate(for: context.date)
                        : viewModel.hudDateLabel
                    watchHUDOverlay(clockText: liveClock, dateText: liveDate)
                }
                .opacity(isLuminanceReduced ? 0.82 : 1.0)
                .transition(.opacity)
            }

            // Floating status pills (Digital Crown time indicator / Scene toast / Demo badge)
            VStack {
                if showCrownBadge || (viewModel.isDemoMode && !viewModel.isHUDVisible) {
                    HStack(spacing: 5) {
                        Image(systemName: viewModel.isDemoMode ? "sun.horizon.fill" : "dial.medium.fill")
                            .font(.system(size: 10, weight: .semibold))
                            .foregroundStyle(Color(red: 1.0, green: 0.83, blue: 0.63))
                        Text(viewModel.formattedLightTime)
                            .font(.system(size: 13, weight: .semibold, design: .rounded).monospacedDigit())
                            .foregroundStyle(.white)
                        Text(viewModel.isDemoMode ? "30s" : "表冠")
                            .font(.system(size: 10, weight: .medium))
                            .foregroundStyle(Color(red: 1.0, green: 0.83, blue: 0.63))
                    }
                    .padding(.horizontal, 10)
                    .padding(.vertical, 4)
                    .background(.ultraThinMaterial, in: Capsule())
                    .transition(.opacity.combined(with: .scale(scale: 0.92)))
                    .padding(.top, 4)
                } else if showSceneToast && !viewModel.isHUDVisible {
                    VStack(spacing: 1) {
                        Text(viewModel.scene.title)
                            .font(.system(size: 13, weight: .semibold))
                            .foregroundStyle(.white)
                        Text(viewModel.scene.elevation)
                            .font(.system(size: 10, weight: .medium))
                            .foregroundStyle(Color(red: 1.0, green: 0.83, blue: 0.63))
                    }
                    .padding(.horizontal, 12)
                    .padding(.vertical, 5)
                    .background(.ultraThinMaterial, in: Capsule())
                    .transition(.opacity.combined(with: .move(edge: .top)))
                    .padding(.top, 4)
                }

                Spacer()

                // Subtle bottom affordance pill when HUD is hidden
                if !viewModel.isHUDVisible && !showCrownBadge && !isLuminanceReduced {
                    HStack(spacing: 6) {
                        Button {
                            WKInterfaceDevice.current().play(.click)
                            showControlSheet = true
                        } label: {
                            HStack(spacing: 4) {
                                if demoSession.isRunning {
                                    Circle()
                                        .fill(Color(red: 1.0, green: 0.83, blue: 0.63))
                                        .frame(width: 5, height: 5)
                                }
                                Image(systemName: "slider.horizontal.3")
                                    .font(.system(size: 12, weight: .semibold))
                            }
                            .foregroundStyle(.white.opacity(0.88))
                            .padding(.horizontal, 10)
                            .padding(.vertical, 5)
                            .background(Color.black.opacity(0.38), in: Capsule())
                        }
                        .buttonStyle(.plain)
                    }
                    .padding(.bottom, 2)
                }
            }
            .animation(.easeInOut(duration: 0.24), value: viewModel.isHUDVisible)
            .animation(.easeInOut(duration: 0.2), value: showCrownBadge)
            .animation(.easeInOut(duration: 0.2), value: showSceneToast)
            .animation(.easeInOut(duration: 0.2), value: viewModel.isDemoMode)
        }
        .contentShape(Rectangle())
        .focusable(true)
        .digitalCrownRotation(
            $crownValue,
            from: 0,
            through: 1439,
            by: 3,
            sensitivity: .medium,
            isContinuous: true,
            isHapticFeedbackEnabled: true
        )
        .onChange(of: crownValue) { _, newValue in
            if ignoreNextCrownChange {
                ignoreNextCrownChange = false
                return
            }
            viewModel.setManualMinute(newValue, pushSync: false)
            revealCrownBadgeTemporarily()
        }
        .onTapGesture {
            WKInterfaceDevice.current().play(.click)
            viewModel.toggleHUD()
        }
        .onLongPressGesture(minimumDuration: 0.45) {
            WKInterfaceDevice.current().play(.directionUp)
            showControlSheet = true
        }
        .gesture(
            DragGesture(minimumDistance: 24)
                .onEnded { value in
                    let dx = value.translation.width
                    let dy = value.translation.height
                    if abs(dx) > abs(dy) && abs(dx) > 28 {
                        WKInterfaceDevice.current().play(.click)
                        if dx < 0 {
                            viewModel.nextScene()
                        } else {
                            viewModel.previousScene()
                        }
                        revealSceneToastTemporarily()
                    } else if dy < -32 {
                        WKInterfaceDevice.current().play(.directionUp)
                        showControlSheet = true
                    }
                }
        )
        .sheet(isPresented: $showControlSheet) {
            WatchControlSheet(viewModel: viewModel) { syncedMinute in
                ignoreNextCrownChange = true
                crownValue = syncedMinute
            }
        }
        .onAppear {
            ignoreNextCrownChange = true
            crownValue = viewModel.crownMinute
            viewModel.onAppear()
            revealSceneToastTemporarily()
        }
        .onDisappear {
            viewModel.onDisappear()
        }
    }

    private func watchHUDOverlay(clockText: String, dateText: String) -> some View {
        let gold = Color(red: 1.0, green: 0.83, blue: 0.63)
        return ZStack {
            VStack(spacing: 0) {
                LinearGradient(
                    colors: [Color(red: 0.02, green: 0.05, blue: 0.11).opacity(0.76), .clear],
                    startPoint: .top,
                    endPoint: .bottom
                )
                .frame(height: 68)
                Spacer()
                LinearGradient(
                    colors: [.clear, Color(red: 0.02, green: 0.05, blue: 0.11).opacity(0.88)],
                    startPoint: .top,
                    endPoint: .bottom
                )
                .frame(height: 82)
            }
            .ignoresSafeArea()

            VStack(spacing: 0) {
                HStack(alignment: .top) {
                    VStack(alignment: .leading, spacing: 1) {
                        Text(clockText)
                            .font(.system(size: 26, weight: .semibold, design: .rounded).monospacedDigit())
                            .foregroundStyle(.white)
                            .lineLimit(1)
                            .minimumScaleFactor(0.8)
                        Text(dateText)
                            .font(.system(size: 11, weight: .medium))
                            .foregroundStyle(.white.opacity(0.78))
                            .lineLimit(1)
                    }
                    Spacer(minLength: 4)
                    if viewModel.hudBatteryPercent >= 0 {
                        HStack(spacing: 3) {
                            Text("\(viewModel.hudBatteryPercent)%")
                                .font(.system(size: 11, weight: .medium, design: .rounded).monospacedDigit())
                            Image(systemName: viewModel.hudExternalPower ? "battery.100.bolt" : "battery.75")
                                .font(.system(size: 11))
                        }
                        .foregroundStyle(viewModel.hudBatteryPercent <= 15 ? Color.red : .white.opacity(0.86))
                        .padding(.top, 5)
                    }
                }
                .padding(.horizontal, 12)
                .padding(.top, 10)

                Spacer()

                VStack(alignment: .leading, spacing: 3) {
                    HStack(spacing: 4) {
                        Image(systemName: "location.fill")
                            .font(.system(size: 9))
                            .foregroundStyle(gold)
                        Text(viewModel.hudCity)
                            .font(.system(size: 11, weight: .medium))
                            .foregroundStyle(.white.opacity(0.92))
                            .lineLimit(1)
                        Spacer()
                        Text(viewModel.lightPhaseLabel)
                            .font(.system(size: 9))
                            .foregroundStyle(.white.opacity(0.62))
                    }

                    HStack(alignment: .firstTextBaseline, spacing: 5) {
                        Image(systemName: viewModel.hudWeatherSymbol)
                            .font(.system(size: 14))
                            .foregroundStyle(gold)
                        Text(viewModel.hudTempText)
                            .font(.system(size: 20, weight: .semibold, design: .rounded))
                            .foregroundStyle(.white)
                        Text(viewModel.hudConditionText)
                            .font(.system(size: 11, weight: .medium))
                            .foregroundStyle(.white.opacity(0.88))
                            .lineLimit(1)
                        Spacer()
                    }

                    HStack {
                        Text(viewModel.hudWindText)
                        Spacer()
                        Text(viewModel.hudHumidityText)
                    }
                    .font(.system(size: 10))
                    .foregroundStyle(.white.opacity(0.72))
                    .lineLimit(1)
                    .minimumScaleFactor(0.85)
                }
                .padding(.horizontal, 12)
                .padding(.bottom, 10)
            }
        }
        .allowsHitTesting(false)
    }

    private func revealCrownBadgeTemporarily() {
        showCrownBadge = true
        crownIdleTask?.cancel()
        crownIdleTask = Task {
            try? await Task.sleep(nanoseconds: 2_500_000_000)
            guard !Task.isCancelled else { return }
            await MainActor.run {
                showCrownBadge = false
                // Sync manual time to iPhone once crown settles
                viewModel.setManualMinute(crownValue, pushSync: true)
            }
        }
    }

    private func revealSceneToastTemporarily() {
        showSceneToast = true
        sceneToastTask?.cancel()
        sceneToastTask = Task {
            try? await Task.sleep(nanoseconds: 1_800_000_000)
            guard !Task.isCancelled else { return }
            await MainActor.run {
                showSceneToast = false
            }
        }
    }
}

private struct WatchControlSheet: View {
    @ObservedObject var viewModel: SnowFrameViewModel
    @ObservedObject private var demoSession = WatchDemoSessionManager.shared
    let onTimeReset: (Double) -> Void
    @Environment(\.dismiss) private var dismiss

    var body: some View {
        NavigationStack {
            List {
                Section {
                    Toggle(isOn: Binding(
                        get: { demoSession.isRunning },
                        set: { enabled in
                            WKInterfaceDevice.current().play(.click)
                            if enabled {
                                demoSession.start()
                            } else {
                                demoSession.stop()
                            }
                        }
                    )) {
                        Label("手持演示常驻", systemImage: "flame.fill")
                    }
                } header: {
                    Text("演示保活")
                } footer: {
                    Text("开启后保持活跃会话，避免息屏后切回系统表盘（建议同时将手表「返回时钟」设为「1小时后」且唤醒时长设为「70秒」）。")
                }

                Section("雪山视角") {
                    ForEach(SnowMountainScene.allCases) { item in
                        Button {
                            WKInterfaceDevice.current().play(.click)
                            viewModel.selectScene(item)
                            dismiss()
                        } label: {
                            HStack {
                                VStack(alignment: .leading, spacing: 2) {
                                    Text(item.title)
                                        .font(.headline)
                                    Text(item.subtitle)
                                        .font(.caption2)
                                        .foregroundStyle(.secondary)
                                }
                                Spacer()
                                if viewModel.scene == item {
                                    Image(systemName: "checkmark.circle.fill")
                                        .foregroundStyle(Color(red: 1.0, green: 0.83, blue: 0.63))
                                }
                            }
                        }
                    }
                }

                Section("日照与时间") {
                    Toggle(isOn: Binding(
                        get: { viewModel.isDemoMode },
                        set: { enabled in
                            if enabled != viewModel.isDemoMode {
                                viewModel.toggleDemoMode()
                            }
                        }
                    )) {
                        Label("30秒昼夜循环", systemImage: "sun.horizon.fill")
                    }

                    if let events = viewModel.solarEvents {
                        Button {
                            viewModel.jumpToSolarPreset(events.firstLightSecond - 900)
                            onTimeReset(viewModel.crownMinute)
                            dismiss()
                        } label: {
                            Label("晨前粉光", systemImage: "sparkles")
                        }

                        Button {
                            viewModel.jumpToSolarPreset(events.firstLightSecond + 360)
                            onTimeReset(viewModel.crownMinute)
                            dismiss()
                        } label: {
                            Label("日照金山", systemImage: "sunrise.fill")
                        }

                        Button {
                            viewModel.jumpToSolarPreset(events.noonSecond)
                            onTimeReset(viewModel.crownMinute)
                            dismiss()
                        } label: {
                            Label("正午雪脊", systemImage: "sun.max.fill")
                        }

                        Button {
                            viewModel.jumpToSolarPreset(events.eveningSecond)
                            onTimeReset(viewModel.crownMinute)
                            dismiss()
                        } label: {
                            Label("日落余晖", systemImage: "sunset.fill")
                        }
                    }

                    Button {
                        viewModel.resetToRealTime()
                        onTimeReset(viewModel.crownMinute)
                        dismiss()
                    } label: {
                        Label("恢复当前真实时间", systemImage: "clock.arrow.circlepath")
                    }
                }

                Section {
                    Toggle(isOn: Binding(
                        get: { viewModel.showHUDOnRaise },
                        set: { enabled in
                            WKInterfaceDevice.current().play(.click)
                            viewModel.setShowHUDOnRaise(enabled)
                        }
                    )) {
                        Label("抬手显示 HUD", systemImage: "clock.badge.checkmark")
                    }
                } header: {
                    Text("HUD 显示设置")
                } footer: {
                    Text(viewModel.showHUDOnRaise
                         ? "开启后：抬腕常驻显示时间、电量与天气，轻点可临时隐藏。"
                         : "关闭后：抬腕仅显示纯净雪山，轻点画面可临时查看 HUD。")
                }

                Section("视差与天气") {
                    Toggle(isOn: Binding(
                        get: { viewModel.isGyroEnabled },
                        set: { _ in viewModel.toggleGyro() }
                    )) {
                        Label("抬腕倾斜视差", systemImage: "gyroscope")
                    }

                    Button {
                        viewModel.recenterMotion()
                        dismiss()
                    } label: {
                        Label("重置当前腕姿为中心", systemImage: "scope")
                    }

                    Button {
                        viewModel.refreshWeatherIfNeeded(force: true)
                    } label: {
                        VStack(alignment: .leading, spacing: 2) {
                            Label("刷新实时天气", systemImage: "cloud.sun.fill")
                            Text(viewModel.weatherSummary)
                                .font(.caption2)
                                .foregroundStyle(.secondary)
                        }
                    }
                }
            }
            .navigationTitle("雪山画框")
        }
    }
}
