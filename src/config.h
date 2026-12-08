#pragma once

// ============ 硬件接线 ============
constexpr int   LED_PIN        = 17;   // WS2812 数据线接的 GPIO
constexpr int   LED_COUNT      = 24;   // 环形灯珠数量
constexpr uint8_t LED_BRIGHTNESS = 48; // 全局亮度上限 0-255，越小越省电、越不刺眼
constexpr int   BUTTON_PIN     = 0;    // 按键（ESP32 板载 BOOT 键就是 GPIO0）
constexpr bool  BUTTON_ACTIVE_LOW = true;

// ============ 状态指示灯 ============
// 1 号灯：测量状态（扫描/连接中快闪，有读数每秒心跳，无数据慢闪）
// 2 号灯：蓝牙连接状态（已连接常亮）
constexpr int  STATUS_LED1_PIN = 4;
constexpr int  STATUS_LED2_PIN = 2;
constexpr bool STATUS_LED_ACTIVE_LOW = false; // 高电平点亮；低电平点亮改成 true

// ============ 环形几何 ============
// 灯珠 0 在环上的角度：0 = 12 点方向，顺时针增加
constexpr int   RING_START_DEG = 0;
// 灯珠编号是否顺时针递增；装反了改成 false
constexpr bool  RING_CLOCKWISE = true;

// ============ 信号映射 ============
// RSSI <= RSSI_MIN 全部熄灭，>= RSSI_MAX 全部点亮。
// 24 颗灯覆盖 60 dBm，约每颗 2.5 dBm。
constexpr int   RSSI_MIN       = -95;
constexpr int   RSSI_MAX       = -35;
constexpr float SMOOTH_ALPHA   = 0.40f; // RSSI 平滑系数，越小越稳、反应越慢
constexpr uint32_t SCAN_PERIOD_MS = 3000; // 扫描模式重新扫描的间隔

// ============ 峰值指针 ============
constexpr uint32_t PEAK_HOLD_MS  = 1500; // 峰值保持时间（毫秒）
constexpr uint32_t PEAK_DECAY_MS = 90;   // 保持结束后每下降 1 格的间隔

// ============ 只关心匹配的 SSID ============
// 留空 = 自动选周围最强的 AP；填文字 = 只看名字里包含该文字的 AP。
// 运行时可被串口命令 filter <文本> 覆盖。
constexpr const char* SSID_FILTER = "";

// ============ 连接模式的默认 WiFi ============
// 留空则启动后不进连接模式，用串口命令 wifi <ssid> <password> 设置一次即可
// （会保存到 NVS，之后掉电不丢）。
constexpr const char* STA_SSID = "";
constexpr const char* STA_PASS = "";
