# SnowFrame for Apple Watch & iPhone · 雪山画框

把日照金山戴在手腕上。本项目将 [LuoBoBo712/SnowFrame](https://github.com/LUOBOBO712/SNOWFRAME) 的原版纯 C++ 37 层视差渲染核、真实天文日照算法与三座雪山数据包完整移植到了 **watchOS（Apple Watch）** 与 **iOS（iPhone 伴侣端）**，并附带 **Windows 本地交互预览器** 与 **GitHub Actions 云端 macOS 自动打包工作流**。

---

## 核心特性

- **原汁原味复用原版 C++ 渲染引擎**：通过 Objective-C++ 桥接层（`Shared/SnowEngine/Bridge/SnowBridge.mm`）直接运行 SnowFrame 的 37 层视差、晨前粉光、日照金山、动态云海、旋转星空与双条带并发渲染（苹果双核 ARM64 轻松跑满 30/60 FPS）。
- **三景全部内置，免 TF 卡、离线可用**：内置 `MEILI30.BIN`（梅里雪山）、`GGCLOSE.BIN`（贡嘎近景）和 `GGWIDE.BIN`（贡嘎远景），总计仅约 4.4 MB。
- **Apple Watch 原生交互体验**：
  - **抬腕倾斜视差**：由 `CoreMotion`（硬件融合陀螺仪+加速度计）驱动，抬腕即校准，静止后如原版画框般优雅回正。
  - **数码表冠（Digital Crown）无级时光机**：转动表冠即可逐分钟拨动 24 小时日照变化（粉光 → 第一缕红光 → 日照金山 → 正午 → 暮色 → 星空）。
  - **手势与控制抽屉**：轻点显隐原版像素风时间/天气/电量 HUD，左右轻扫切换三景，上滑或长按呼出设置抽屉（30 秒昼夜演示、快捷日照时刻、陀螺仪回正）。
- **iPhone 伴侣端 + `WatchConnectivity` 实时同步**：手机上切换雪山、拖动 24 小时渐变时间轴、开关 30 秒昼夜演示，自动同步到 Apple Watch。
- **实时天气与真实电量**：通过免费免 Key 的 Open-Meteo 获取实时天气（断网自动读取缓存或降级显示），并读取手表/手机真实电量。

> **关于 Apple Watch 表盘的说明**
> watchOS 不开放第三方自定义动态表盘 API，因此本项目以**独立全屏原生 watchOS App** 形态运行。建议在 Apple Watch 的「设置 → 通用 → 返回时钟」中将返回时间设为 **1 小时后**，抬腕即可常驻雪山画框。

---

## 目录结构

```text
├── project.yml                         # XcodeGen 工程定义（iOS App + 嵌入式 watchOS App）
├── .github/workflows/build-apple.yml   # GitHub Actions 云端 macOS 自动编译并产出 .ipa
├── Shared/
│   ├── SnowEngine/
│   │   ├── board/                      # 精选上游 MIT/OFL 纯 C++ 渲染内核（已移除乐鑫专有音频库）
│   │   ├── Assets/                     # MEILI30.BIN / GGCLOSE.BIN / GGWIDE.BIN
│   │   └── Bridge/                     # SnowBridge.h / SnowBridge.mm / Bridging Header
│   └── Swift/                          # 共享场景、天气、CoreMotion、ViewModel 与 WatchConnectivity 同步
├── SnowFrameWatch/                     # 原生 watchOS 10+ 手表端应用
├── SnowFrameiOS/                       # 原生 iOS 17+ 伴侣端应用
└── web-preview/                        # Windows 本地 Apple Watch & iPhone 交互预览器（真 WASM 核）
```

---

## 一、Windows 上立刻体验本地预览（无需 Mac）

在项目根目录执行：

```powershell
python web-preview\serve.py
```

浏览器会自动打开 `http://127.0.0.1:8088/`：
- **手表区**：鼠标拖动模拟抬腕倾斜，**鼠标滚轮**或拖拽侧边橙圈模拟旋转数码表冠，轻点切换 HUD，左右扫切换三景。
- **手机区**：与手表区实时联动，支持 24 小时渐变滑块、日照快捷锚点与 30 秒昼夜演示。
- **真机手机浏览器预览**：终端会打印本机局域网地址，用同一 Wi-Fi 下的 iPhone Safari 打开即可体验。

---

## 二、Windows 无 Mac 环境：云端编译 `.ipa` 并装到真机

由于苹果 iOS / watchOS SDK 仅运行在 macOS 上，Windows 无法直接编译苹果二进制，但可以借助 **GitHub Actions 免费提供的 macOS 运行环境**自动编出 `.ipa`：

### 第 1 步：云端自动编译 `.ipa`
1. 在 GitHub 上新建一个仓库（公开或私有均可），把本目录代码推送上去：
   ```powershell
   git init
   git add .
   git commit -m "Initial SnowFrame Apple Watch & iPhone port"
   git branch -M main
   git remote add origin https://github.com/<你的用户名>/<仓库名>.git
   git push -u origin main
   ```
2. 打开 GitHub 仓库的 **Actions** 页面，等待 `Build iOS & watchOS IPA` 运行完成（约 3~5 分钟）。
3. 在运行结果底部的 **Artifacts** 中下载 `SnowFrame-iOS-Watch-Unsigned-IPA`（解压得到 `SnowFrame-iOS-Watch-Unsigned.ipa`，内部同时包含 iPhone App 与 `Watch/SnowFrameWatch.app`）。

### 第 2 步：安装到你的真机 iPhone 与 Apple Watch

根据你的条件选择最合适的方式：

#### 方式 A：在 Windows 上用 Sideloadly / AltServer 插线装机（免费 Apple ID）
1. 在 Windows 安装 iTunes（官网版非商店版）与 [Sideloadly](https://sideloadly.io/)。
2. 用数据线连接 iPhone 并信任电脑，将下载好的 `SnowFrame-iOS-Watch-Unsigned.ipa` 拖入 Sideloadly，输入你的 Apple ID 点击 Start。
3. 安装后在 iPhone 的「设置 → 通用 → VPN 与设备管理」中信任开发者证书即可打开。
> **注意**：免费个人 Apple ID 在侧载含 Watch 扩展的 `.ipa` 时，常会遇到免费账号 App ID 数量或 Watch 签名校验限制（若提示 Watch 扩展签名失败，iPhone 端可正常安装；要把手表端稳定装进 Apple Watch，建议采用方式 B 或方式 C）。

#### 方式 B：有 Mac 或借用一次 Mac，用 Xcode 直接插线安装（最稳定，免费 Apple ID 也支持手表真机！）
1. 在 Mac 上安装 Xcode 与 XcodeGen（`brew install xcodegen`）。
2. 在项目根目录运行：
   ```bash
   xcodegen generate
   open SnowFrameApple.xcodeproj
   ```
3. 在 Xcode 中分别给 `SnowFrame` 和 `SnowFrameWatch` 两个 Target 的 **Signing & Capabilities** 选择你的 Personal Team（免费 Apple ID 即可），将 Bundle Identifier 改为你自己的唯一前缀（例如 `com.yourname.snowframe` 与 `com.yourname.snowframe.watchkitapp`，并同步修改 `SnowFrameWatch/Info.plist` 中的 `WKCompanionAppBundleIdentifier`）。
4. 插线连接 iPhone，目标选你的 iPhone 或配对的 Apple Watch，点击 **Run (⌘R)** 即可同时装进手机和手表。

#### 方式 C：Apple 开发者账号 + TestFlight（全程无需 Mac）
若拥有付费 Apple Developer 账号，可在 GitHub Actions 中配置证书与描述文件，自动签名上传 TestFlight，手机装好后 Apple Watch 自动同步安装。

---

## 许可与致谢

本项目原创适配代码采用 [MIT License](LICENSE)。原版渲染内核、Noto Sans SC 字体、Copernicus Sentinel-2 / WorldDEM-30 地形与 Open-Meteo 天气归属声明详见 [THIRD_PARTY.md](THIRD_PARTY.md)。
