#pragma once

// ============================================================================
// config.h —— 全项目的硬件接线与可调参数集中地
// ----------------------------------------------------------------------------
// 改硬件接线、调灯珠颜色/亮度、调信号强度映射范围，都在这里改，不用去翻业务代码。
// 所有值都是编译期常量（constexpr），不占用运行内存。
// ============================================================================

// ===================== 灯环（WS2812）硬件 =====================
// 24 颗 WS2812 灯珠排成环形，数据线接 ESP32 的 GPIO17。
constexpr int      LED_PIN        = 17;   // WS2812 数据线（DIN）接的 GPIO
constexpr int      LED_COUNT      = 24;   // 灯珠总数（环上一圈）

// ===================== 两颗状态指示灯 =====================
// IO4：测量状态（连接中快闪 / 已连接慢呼吸 / 未配置中速）
// IO2：连接状态（已连接常亮，未连接熄灭）
// 这两颗是普通 LED（不是 WS2812），用 PWM 呼吸。
constexpr int   STATUS_LED1_PIN    = 4;
constexpr int   STATUS_LED2_PIN    = 2;
// LED 的极性：true = 低电平点亮（共阳/上拉到 VCC），false = 高电平点亮（共阴/接地）。
// 接法不确定时就试一下：接反了 LED 常亮不呼吸，把这个值反过来即可。
constexpr bool  STATUS_LED_ACTIVE_LOW = false;

// ===================== 模式切换按键（BOOT 键） =====================
// 短按 BOOT 键在两种显示模式间切换：
//   模式 1：连接目标路由器，测它的信号强度（默认）
//   模式 2：扫描 WiFi 各信道的占用情况
// ESP32 板载 BOOT 键就是 GPIO0，按下时接地（低电平）。
constexpr int   BUTTON_PIN       = 0;
constexpr bool  BUTTON_ACTIVE_LOW = true; // BOOT 键按下 = 低电平，所以 true

// ===================== 亮度调节（按键 GPIO46） =====================
// 短按 GPIO46 在 4 档亮度之间循环切换（单击一次换一档），第一档最暗、第四档最亮。
// 值越大越亮越费电；灯多时别拉满，否则 24 颗灯 + WiFi 的电流尖峰会压垮 3.3V。
//
// ⚠ 引脚提醒：经典 ESP32（esp32dev 开发板）只有 GPIO0~39，根本没有 GPIO46。
//   GPIO46 只存在于 ESP32-S2/S3 等芯片。如果你这块板子确实是经典 ESP32，
//   请把 BRIGHTNESS_BUTTON_PIN 改成一个空闲的普通 GPIO（如 32/33/25/26/27）。
constexpr uint8_t BRIGHTNESS_LEVELS[]      = { 16, 48, 96, 160 }; // 4 档亮度（0~255）
constexpr uint8_t BRIGHTNESS_LEVEL_COUNT   = 4;   // 档位数（= 数组长度）
constexpr uint8_t BRIGHTNESS_DEFAULT_INDEX = 0;   // 上电默认档（0 = 最暗 16，避免刺眼）
constexpr int    BRIGHTNESS_BUTTON_PIN     = 46;  // 亮度调节键接的 GPIO
constexpr bool   BRIGHTNESS_BUTTON_ACTIVE_LOW = true; // 按下=低电平（内部上拉）

// ===================== 环形几何 =====================
// 灯珠 0 在环上的角度：0 = 12 点钟方向，顺时针增加。
// 信号刻度从「12 点方向」开始，顺时针绕一圈点亮。
constexpr int   RING_START_DEG = 0;
// 灯珠编号是否顺时针递增。如果装反了（刻度方向和你预期相反），改成 false 就行。
constexpr bool  RING_CLOCKWISE = true;

// ===================== 信号强度映射 =====================
// RSSI（接收信号强度）是负的 dBm，数值越大（越接近 0）信号越强。
// 这里把 RSSI 线性映射到 0~1 的比例 q，再乘 LED_COUNT 得到点亮的灯数。
//   RSSI >= RSSI_MAX（-35 dBm）  → q=1，24 颗全亮（信号满格）
//   RSSI <= RSSI_MIN（-95 dBm）  → q=0，全部熄灭（信号太弱）
// 中间 60 dBm 的跨度由 24 颗灯覆盖，约每颗 2.5 dBm。
constexpr int   RSSI_MIN      = -95;   // 最弱（低于这个就全灭）
constexpr int   RSSI_MAX      = -35;   // 最强（高于这个就全亮）

// RSSI 平滑系数（指数移动平均 EMA，0~1）。
// 无线信号本身会跳动，直接用原始值灯会抖得厉害；EMA 把相邻读数加权平均。
//   alpha 越小 → 越平滑、越稳，但反应越慢（灯变化滞后）
//   alpha 越大 → 反应越快，但抖动越明显
// 0.40 是兼顾稳定与响应的常用值。
constexpr float SMOOTH_ALPHA = 0.40f;

// ===================== 信道扫描 =====================
// 2.4GHz WiFi 有 1~13 共 13 个信道。信道扫描模式下，一颗灯对应一个信道，
// 颜色表示该信道上有多少个 AP（占用程度，见 ring.cpp 的 occupancyColor）。
constexpr uint32_t CHANNEL_SCAN_PERIOD_MS = 3000; // 信道扫描模式下重新扫描的间隔
constexpr uint8_t  WIFI_CHANNEL_COUNT = 13;       // 2.4GHz 信道数（1~13）

// ===================== 峰值指针 =====================
// 信号最强时，一颗灰色灯会停在「历史最高点」，慢慢回落——就像音响的峰值表。
constexpr uint32_t PEAK_HOLD_MS  = 1500; // 峰值在最高点保持多少毫秒再开始回落
constexpr uint32_t PEAK_DECAY_MS = 90;   // 保持结束后，每下降 1 格间隔多少毫秒

// ===================== 连接模式默认 WiFi =====================
// 两个都留空：启动后不自动连接，用串口命令 wifi <ssid> <密码> 设置一次，
// 之后会保存到 NVS，掉电也不丢。也可以直接在这里填死默认值。
constexpr const char* STA_SSID = "";  // 默认目标路由器名（留空 = 用串口配置）
constexpr const char* STA_PASS = "";  // 默认目标路由器密码
