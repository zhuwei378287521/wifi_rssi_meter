---
name: esp32-wifi-meter
description: ESP32 + 24×WS2812 环形 WiFi 检测器（测路由器信号强度 + 扫描 2.4GHz 信道占用）的开发上下文、架构与开发计划。当需要在此项目上继续开发、改功能或排查问题时使用。
---

# ESP32 环形 WiFi 检测器

## 项目是什么

用 ESP32 + 24 颗 WS2812 灯珠做成的 WiFi 检测器，两种显示模式，短按 BOOT 键（GPIO0）切换：

1. **信号强度**（默认）：连接目标路由器，连续读 `WiFi.RSSI()`，信号越强灯越多越绿。
2. **信道占用**：扫描周围 WiFi，统计 1~13 每个信道的 AP 数，一颗灯=一个信道，越红越拥挤。

## 关键决策

- **已砍掉 BLE**：ESP32 只有一个 2.4GHz 射频，WiFi/BLE 共存极不稳定（BLE 连接时 WiFi 扫描会卡死）。只保留 WiFi 一个协议。
- **目标路由器通过串口命令配置**（`wifi <ssid> <密码>`），存 NVS 掉电不丢。

## 硬件接线

- WS2812 数据线 → GPIO17（24 颗）
- 状态灯 1 → IO4（PWM 呼吸）、状态灯 2 → IO2（连接常亮）
- BOOT 键 → GPIO0（切换模式）

## 代码结构（src/，每个组件一个文件）

- `main.cpp` — 模式切换 + 每帧调度
- `meter.*` — 连接 + RSSI 测量 + EMA 平滑（信号强度模式）
- `chscan.*` — 异步扫描 + 按信道统计 AP（信道占用模式）
- `ring.*` — WS2812 渲染（信号刻度 / 信道占用 / 开机动画）
- `status_led.*` — 两颗状态灯 PWM 呼吸
- `button.*` — BOOT 键短按/长按检测
- `console.*` — 串口命令 + 状态上报
- `config.h` — 所有硬件接线与可调参数

## 环境

- PlatformIO `espressif32@8.0.0`（Arduino core 3.3.12），依赖 `Adafruit NeoPixel`
- 分区 `huge_app.csv`
- 编译 `pio run`，烧录 `pio run -t upload`，监视 `pio device monitor`

## 已知坑

- **上电要彻底断电**（拔 USB 重插），软复位偶尔会卡在 `entry 0x4008059c`（射频留坏状态）。
- **3.3V 要稳**：24 颗灯 + WiFi 有电流尖峰，不稳会启动卡死；灯带建议单独 5V 供电。
- GPIO2 是启动 strapping 引脚，改接法时留意别在复位瞬间拉死它。

## 完整文档

详细的开发文档与计划见仓库根目录的 `DEVELOPMENT.md`。
