# 第三方源码、地形数据与开源许可声明

本项目基于 [LuoBoBo712/SnowFrame](https://github.com/LuoBoBo712/SnowFrame)（MIT）的纯 C++ 渲染内核与三景数据包移植至 Apple Watch（watchOS）与 iPhone（iOS），**已彻底移除仅限乐鑫芯片使用的 `esp_audio_codec` 等专有组件**。

## 原版渲染核与字体

- **SnowFrame 渲染引擎与离线预览**：采用 MIT License，详见 [LICENSE](LICENSE)。
- **Noto Sans SC 点阵字形**：采用 SIL Open Font License 1.1，详见 `Shared/SnowEngine/board/components/snow/OFL.txt`。

## 山体地形与卫星影像数据

以下归属声明沿用自上游 SnowFrame：

- Contains modified Copernicus Sentinel data (2024, 2025), processed by ESA. (Sentinel-2 L2A)
- produced using Copernicus WorldDEM-30 © DLR e.V. 2010-2014 and © Airbus Defence and Space GmbH 2014-2018 provided under COPERNICUS by the European Union and ESA; all rights reserved.
- produced using Copernicus WorldDEM-90 © DLR e.V. 2010-2014 and © Airbus Defence and Space GmbH 2014-2018 provided under COPERNICUS by the European Union and ESA. All rights reserved.
- 贡嘎山脊轮廓参考 Kogo 的 Minya Konka West Summit Range（2010-10-16），沿用 CC BY-SA 3.0。

## 在线天气与定位服务

- 实时天气数据由 [Open-Meteo](https://open-meteo.com/) 提供（CC BY 4.0）。
- 自动城市估算使用 [ipwho.is](https://ipwho.is/)。
