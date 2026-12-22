import SwiftUI
import UIKit

struct iOSContentView: View {
    @ObservedObject var viewModel: SnowFrameViewModel
    @ObservedObject private var watchSync = WatchSyncManager.shared

    @State private var showWatchGuide = false
    @State private var keepScreenAwake = false

    private let sandGold = Color(red: 1.0, green: 0.83, blue: 0.63)
    private let bgTop = Color(red: 0.08, green: 0.13, blue: 0.19)
    private let bgBottom = Color(red: 0.03, green: 0.05, blue: 0.08)

    var body: some View {
        ZStack {
            LinearGradient(colors: [bgTop, bgBottom], startPoint: .top, endPoint: .bottom)
                .ignoresSafeArea()

            ScrollView(showsIndicators: false) {
                VStack(spacing: 16) {
                    headerSection
                    frameCanvasSection
                    scenePickerSection
                    solarTimelineSection
                    actionBarSection
                }
                .padding(.horizontal, 18)
                .padding(.vertical, 12)
            }
        }
        .sheet(isPresented: $showWatchGuide) {
            WatchSetupGuideSheet()
        }
        .onAppear {
            viewModel.onAppear()
        }
        .onDisappear {
            UIApplication.shared.isIdleTimerDisabled = false
            viewModel.onDisappear()
        }
    }

    // MARK: - Header

    private var headerSection: some View {
        HStack(alignment: .center) {
            VStack(alignment: .leading, spacing: 3) {
                HStack(spacing: 8) {
                    Text(viewModel.scene.title)
                        .font(.system(size: 24, weight: .semibold))
                        .foregroundStyle(.white)
                    Text(viewModel.scene.elevation)
                        .font(.caption.weight(.medium))
                        .foregroundStyle(sandGold)
                        .padding(.horizontal, 7)
                        .padding(.vertical, 2)
                        .background(sandGold.opacity(0.14), in: Capsule())
                }
                Text(viewModel.scene.subtitle)
                    .font(.footnote)
                    .foregroundStyle(.white.opacity(0.68))
            }

            Spacer()

            Button {
                showWatchGuide = true
            } label: {
                HStack(spacing: 5) {
                    Image(systemName: "applewatch")
                        .font(.system(size: 13, weight: .semibold))
                    Text(watchStatusText)
                        .font(.caption2.weight(.medium))
                }
                .foregroundStyle(watchSync.isReachable ? sandGold : .white.opacity(0.75))
                .padding(.horizontal, 10)
                .padding(.vertical, 6)
                .background(
                    (watchSync.isReachable ? sandGold.opacity(0.16) : Color.white.opacity(0.08)),
                    in: Capsule()
                )
            }
        }
    }

    private var watchStatusText: String {
        if watchSync.isReachable { return "手表在线" }
        if watchSync.isWatchAppInstalled { return "已同步手表" }
        if watchSync.isPaired { return "待装手表端" }
        return "手表说明"
    }

    // MARK: - Interactive 480x480 SnowFrame Canvas

    private var frameCanvasSection: some View {
        GeometryReader { geo in
            let side = geo.size.width
            ZStack {
                RoundedRectangle(cornerRadius: 26, style: .continuous)
                    .fill(Color.black)

                if let cgImage = viewModel.renderedImage {
                    Image(decorative: cgImage, scale: 1.0)
                        .resizable()
                        .interpolation(.medium)
                        .aspectRatio(contentMode: .fill)
                        .frame(width: side, height: side)
                        .clipShape(RoundedRectangle(cornerRadius: 26, style: .continuous))
                } else {
                    VStack(spacing: 10) {
                        ProgressView()
                            .tint(sandGold)
                        Text("正在载入雪山渲染核…")
                            .font(.footnote)
                            .foregroundStyle(.secondary)
                    }
                }

                if viewModel.isHUDVisible {
                    iosHUDOverlay
                        .clipShape(RoundedRectangle(cornerRadius: 26, style: .continuous))
                        .transition(.opacity)
                }
            }
            .animation(.easeInOut(duration: 0.24), value: viewModel.isHUDVisible)
            .overlay(
                RoundedRectangle(cornerRadius: 26, style: .continuous)
                    .strokeBorder(Color.white.opacity(0.12), lineWidth: 1)
            )
            .shadow(color: .black.opacity(0.55), radius: 24, x: 0, y: 14)
            .contentShape(RoundedRectangle(cornerRadius: 26, style: .continuous))
            .onTapGesture {
                viewModel.toggleHUD()
            }
            .gesture(
                DragGesture(minimumDistance: 6)
                    .onChanged { value in
                        let nx = max(-1, min(1, value.translation.width / (side * 0.35)))
                        let ny = max(-1, min(1, -value.translation.height / (side * 0.35)))
                        viewModel.updateManualDrag(x: nx, y: ny)
                    }
                    .onEnded { _ in
                        viewModel.endManualDrag()
                    }
            )
        }
        .aspectRatio(1, contentMode: .fit)
    }

    private var iosHUDOverlay: some View {
        ZStack {
            VStack(spacing: 0) {
                LinearGradient(
                    colors: [Color(red: 0.02, green: 0.05, blue: 0.11).opacity(0.75), .clear],
                    startPoint: .top,
                    endPoint: .bottom
                )
                .frame(height: 110)
                Spacer()
                LinearGradient(
                    colors: [.clear, Color(red: 0.02, green: 0.05, blue: 0.11).opacity(0.88)],
                    startPoint: .top,
                    endPoint: .bottom
                )
                .frame(height: 132)
            }

            VStack {
                HStack(alignment: .top) {
                    VStack(alignment: .leading, spacing: 2) {
                        Text(viewModel.hudClockTime)
                            .font(.system(size: 42, weight: .semibold, design: .rounded).monospacedDigit())
                            .foregroundStyle(.white)
                        Text(viewModel.hudDateLabel)
                            .font(.subheadline.weight(.medium))
                            .foregroundStyle(.white.opacity(0.82))
                    }
                    Spacer()
                    if viewModel.hudBatteryPercent >= 0 {
                        HStack(spacing: 5) {
                            Text("\(viewModel.hudBatteryPercent)%")
                                .font(.footnote.weight(.medium).monospacedDigit())
                            Image(systemName: viewModel.hudExternalPower ? "battery.100.bolt" : "battery.75")
                                .font(.footnote)
                        }
                        .foregroundStyle(.white.opacity(0.88))
                        .padding(.top, 8)
                    }
                }
                .padding(.horizontal, 20)
                .padding(.top, 16)

                Spacer()

                VStack(alignment: .leading, spacing: 6) {
                    HStack(spacing: 5) {
                        Image(systemName: "location.fill")
                            .font(.caption2)
                            .foregroundStyle(sandGold)
                        Text(viewModel.hudCity)
                            .font(.subheadline.weight(.medium))
                            .foregroundStyle(.white)
                    }

                    HStack(alignment: .center) {
                        HStack(alignment: .firstTextBaseline, spacing: 6) {
                            Image(systemName: viewModel.hudWeatherSymbol)
                                .font(.title3)
                                .foregroundStyle(sandGold)
                            Text(viewModel.hudTempText)
                                .font(.system(size: 28, weight: .semibold, design: .rounded))
                                .foregroundStyle(.white)
                            Text(viewModel.hudConditionText)
                                .font(.subheadline.weight(.medium))
                                .foregroundStyle(.white.opacity(0.9))
                        }
                        Spacer()
                        VStack(alignment: .trailing, spacing: 2) {
                            Text(viewModel.hudWindText)
                            Text(viewModel.hudHumidityText)
                        }
                        .font(.caption)
                        .foregroundStyle(.white.opacity(0.82))
                    }

                    Divider().overlay(Color.white.opacity(0.22))

                    HStack {
                        Text(viewModel.hudWeatherSource)
                        Spacer()
                        Text(viewModel.lightPhaseLabel)
                    }
                    .font(.caption2)
                    .foregroundStyle(.white.opacity(0.62))
                }
                .padding(.horizontal, 20)
                .padding(.bottom, 14)
            }
        }
        .allowsHitTesting(false)
    }

    // MARK: - Scene Switcher

    private var scenePickerSection: some View {
        HStack(spacing: 8) {
            ForEach(SnowMountainScene.allCases) { item in
                let selected = (viewModel.scene == item)
                Button {
                    viewModel.selectScene(item)
                } label: {
                    VStack(spacing: 3) {
                        Text(item.shortTitle)
                            .font(.subheadline.weight(.semibold))
                            .foregroundStyle(selected ? sandGold : .white.opacity(0.88))
                        Text(item.elevation)
                            .font(.caption2)
                            .foregroundStyle(selected ? sandGold.opacity(0.85) : .white.opacity(0.5))
                    }
                    .frame(maxWidth: .infinity)
                    .padding(.vertical, 10)
                    .background(
                        RoundedRectangle(cornerRadius: 14, style: .continuous)
                            .fill(selected ? sandGold.opacity(0.14) : Color.white.opacity(0.06))
                    )
                    .overlay(
                        RoundedRectangle(cornerRadius: 14, style: .continuous)
                            .strokeBorder(selected ? sandGold.opacity(0.55) : Color.white.opacity(0.08), lineWidth: 1)
                    )
                }
            }
        }
    }

    // MARK: - Solar Time & 30s Day Cycle

    private var solarTimelineSection: some View {
        VStack(alignment: .leading, spacing: 10) {
            HStack {
                VStack(alignment: .leading, spacing: 2) {
                    Text(viewModel.lightPhaseLabel)
                        .font(.caption.weight(.medium))
                        .foregroundStyle(.white.opacity(0.65))
                    Text(viewModel.formattedLightTime)
                        .font(.system(size: 28, weight: .semibold, design: .rounded).monospacedDigit())
                        .foregroundStyle(sandGold)
                }

                Spacer()

                Button {
                    viewModel.toggleDemoMode()
                } label: {
                    HStack(spacing: 6) {
                        Image(systemName: viewModel.isDemoMode ? "pause.fill" : "play.fill")
                            .font(.caption.weight(.bold))
                        Text(viewModel.isDemoMode ? "停止延时" : "30秒昼夜")
                            .font(.footnote.weight(.semibold))
                    }
                    .foregroundStyle(viewModel.isDemoMode ? Color.black : sandGold)
                    .padding(.horizontal, 14)
                    .padding(.vertical, 9)
                    .background(
                        viewModel.isDemoMode ? sandGold : sandGold.opacity(0.14),
                        in: Capsule()
                    )
                }
            }

            // Day-night gradient backdrop behind the slider
            ZStack {
                LinearGradient(
                    stops: [
                        .init(color: Color(red: 0.16, green: 0.24, blue: 0.42), location: 0.00),
                        .init(color: Color(red: 0.96, green: 0.65, blue: 0.69), location: 0.29),
                        .init(color: Color(red: 0.99, green: 0.75, blue: 0.50), location: 0.34),
                        .init(color: Color(red: 0.68, green: 0.85, blue: 0.99), location: 0.52),
                        .init(color: Color(red: 0.99, green: 0.70, blue: 0.48), location: 0.76),
                        .init(color: Color(red: 0.36, green: 0.30, blue: 0.45), location: 0.83),
                        .init(color: Color(red: 0.15, green: 0.22, blue: 0.38), location: 1.00)
                    ],
                    startPoint: .leading,
                    endPoint: .trailing
                )
                .frame(height: 6)
                .clipShape(Capsule())

                Slider(
                    value: Binding(
                        get: { Double(viewModel.currentLightSecond) / 60.0 },
                        set: { newMinute in
                            viewModel.setManualMinute(newMinute, pushSync: false)
                        }
                    ),
                    in: 0...1439,
                    step: 1
                ) { editing in
                    if !editing && viewModel.isManualTime {
                        viewModel.setManualMinute(viewModel.crownMinute, pushSync: true)
                    }
                }
                .tint(.clear)
            }

            // Quick solar milestones computed from the active summit's real horizon
            if let events = viewModel.solarEvents {
                HStack(spacing: 6) {
                    presetButton("粉光") { viewModel.jumpToSolarPreset(events.firstLightSecond - 900) }
                    presetButton("金山") { viewModel.jumpToSolarPreset(events.firstLightSecond + 360) }
                    presetButton("正午") { viewModel.jumpToSolarPreset(events.noonSecond) }
                    presetButton("日落") { viewModel.jumpToSolarPreset(events.eveningSecond) }
                    presetButton("星空") { viewModel.jumpToSolarPreset(23 * 3600) }
                    presetButton("实时", highlight: !viewModel.isManualTime && !viewModel.isDemoMode) {
                        viewModel.resetToRealTime()
                    }
                }
            }
        }
        .padding(14)
        .background(Color.white.opacity(0.05), in: RoundedRectangle(cornerRadius: 18, style: .continuous))
        .overlay(
            RoundedRectangle(cornerRadius: 18, style: .continuous)
                .strokeBorder(Color.white.opacity(0.08), lineWidth: 1)
        )
    }

    private func presetButton(_ title: String, highlight: Bool = false, action: @escaping () -> Void) -> some View {
        Button(action: action) {
            Text(title)
                .font(.caption.weight(.medium))
                .foregroundStyle(highlight ? sandGold : .white.opacity(0.82))
                .frame(maxWidth: .infinity)
                .padding(.vertical, 7)
                .background(
                    highlight ? sandGold.opacity(0.16) : Color.white.opacity(0.06),
                    in: RoundedRectangle(cornerRadius: 9, style: .continuous)
                )
        }
    }

    // MARK: - Bottom Action Bar

    private var actionBarSection: some View {
        VStack(spacing: 10) {
            HStack(spacing: 8) {
                toolButton(
                    icon: "hand.raised.fill",
                    label: viewModel.showHUDOnRaise ? "抬手HUD开" : "抬手HUD关",
                    active: viewModel.showHUDOnRaise
                ) {
                    viewModel.setShowHUDOnRaise(!viewModel.showHUDOnRaise)
                }

                toolButton(
                    icon: "clock.badge.checkmark",
                    label: viewModel.isHUDVisible ? "隐藏HUD" : "临时HUD",
                    active: viewModel.isHUDVisible
                ) {
                    viewModel.toggleHUD()
                }

                toolButton(
                    icon: keepScreenAwake ? "sun.max.fill" : "moon.zzz.fill",
                    label: keepScreenAwake ? "常亮已开" : "演示常亮",
                    active: keepScreenAwake
                ) {
                    keepScreenAwake.toggle()
                    UIApplication.shared.isIdleTimerDisabled = keepScreenAwake
                }

                toolButton(icon: "scope", label: "姿态回正", active: false) {
                    viewModel.recenterMotion()
                }
            }

            HStack {
                Text(viewModel.weatherSummary)
                Spacer()
                Text(viewModel.scene.coordinateLabel)
            }
            .font(.caption2)
            .foregroundStyle(.white.opacity(0.48))
            .padding(.horizontal, 4)
        }
    }

    private func toolButton(icon: String, label: String, active: Bool, action: @escaping () -> Void) -> some View {
        Button(action: action) {
            VStack(spacing: 5) {
                Image(systemName: icon)
                    .font(.system(size: 16, weight: .medium))
                Text(label)
                    .font(.caption2.weight(.medium))
            }
            .foregroundStyle(active ? sandGold : .white.opacity(0.82))
            .frame(maxWidth: .infinity)
            .padding(.vertical, 10)
            .background(
                active ? sandGold.opacity(0.14) : Color.white.opacity(0.06),
                in: RoundedRectangle(cornerRadius: 13, style: .continuous)
            )
        }
    }
}

private struct WatchSetupGuideSheet: View {
    @Environment(\.dismiss) private var dismiss

    var body: some View {
        NavigationStack {
            List {
                Section("手表端手势说明") {
                    Label("转动数码表冠：无级拨动 24 小时日照金山", systemImage: "dial.medium.fill")
                    Label("轻点画面：显示/隐藏像素风时间、天气与电量", systemImage: "hand.tap.fill")
                    Label("左右轻扫：在梅里、贡嘎近景、贡嘎远景间切换", systemImage: "hand.draw.fill")
                    Label("上滑或长按：打开控制抽屉（30秒演示、预设、陀螺仪）", systemImage: "slider.horizontal.3")
                }

                Section("让雪山画框在手表上更持久显示") {
                    Text("由于 watchOS 不开放第三方动态表盘，建议在 Apple Watch 的「设置 → 通用 → 返回时钟」中将返回时间设为「1 小时后」，抬腕即可直接看到雪山画框。")
                        .font(.footnote)
                        .foregroundStyle(.secondary)
                }

                Section("开源致谢") {
                    Text("渲染引擎与雪山地形光照数据移植自 LuoBoBo712/SnowFrame（MIT）。地形与卫星影像来自 Copernicus Sentinel-2 与 WorldDEM-30，天气数据由 Open-Meteo 提供。")
                        .font(.footnote)
                        .foregroundStyle(.secondary)
                }
            }
            .navigationTitle("Apple Watch 指南")
            .toolbar {
                ToolbarItem(placement: .topBarTrailing) {
                    Button("完成") { dismiss() }
                }
            }
        }
    }
}
