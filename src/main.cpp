// ============================================================================
// ESP32 + 24 x WS2812 环形 WiFi 检测器
// ----------------------------------------------------------------------------
// 两种显示模式，短按 BOOT 键（GPIO0）切换：
//
//   模式 1 · 信号强度（默认）：连上目标路由器，实时把 WiFi.RSSI() 显示在
//            一圈 24 颗灯珠上——信号越强灯越满、越绿，越弱越少、越红。
//
//   模式 2 · 信道占用：扫描周围 WiFi，统计 1~13 每个信道上有几个 AP，
//            一颗灯对应一个信道，颜色越红表示该信道越拥挤。
//
// 配置方式（USB 串口，115200 波特）：
//   wifi <ssid> <密码>   设置目标路由器并连接（存 NVS，掉电不丢）
//   list                 扫描列出附近 WiFi
//   help                 帮助
//
// 模块划分（每个组件一个文件）：
//   meter        连接 + RSSI 测量（信号强度模式的核心）
//   chscan       信道占用扫描（信道占用模式的核心）
//   ring         24 颗 WS2812 灯环渲染（两种模式的画面）
//   status_led   两颗普通状态灯（IO4/IO2）的 PWM 呼吸
//   button       BOOT 键短按/长按检测（模式切换）
//   brightness   GPIO46 亮度键（短按循环 4 档亮度）
//   console      串口命令 + 状态上报
//   config.h     所有硬件接线与可调参数
// ============================================================================

#include <Arduino.h>

#include "brightness.h"
#include "button.h"
#include "chscan.h"
#include "config.h"
#include "console.h"
#include "meter.h"
#include "ring.h"
#include "status_led.h"

// ----------------------------------------------------------------------------
// 显示模式枚举 + 当前模式
// ----------------------------------------------------------------------------
enum Mode {
  MODE_RSSI,    // 连接目标路由器，测信号强度（默认）
  MODE_CHANNEL, // 扫描各信道的占用情况
};
static Mode sMode = MODE_RSSI;

// ----------------------------------------------------------------------------
// BOOT 键短按回调：在两种模式间切换
// ----------------------------------------------------------------------------
static void onShortPress() {
  if (sMode == MODE_RSSI) {
    // 信号强度 -> 信道占用
    sMode = MODE_CHANNEL;
    meterPause();  // 断开 WiFi，把射频让出来给信道扫描用
    chscanBegin(); // 清空旧数据，开始扫描
    Serial.println("[模式] 信道占用扫描");
  } else {
    // 信道占用 -> 信号强度
    sMode = MODE_RSSI;
    meterResume(); // 重新连接目标路由器
    Serial.println("[模式] 信号强度");
  }
}

// ----------------------------------------------------------------------------
// 开机初始化（Arduino 框架在启动后只调用一次）
// ----------------------------------------------------------------------------
void setup() {
  Serial.begin(115200); // 打开 USB 串口
  delay(200);           // 等串口稳定，避免开头几行打印丢失

  statusLedBegin();     // 初始化两颗状态灯
  ringBegin();          // 初始化 WS2812 灯带
  meterBegin();         // 初始化 WiFi 并开始连接目标路由器
  consoleBegin();       // 打印串口帮助
  buttonBegin();        // 初始化 BOOT 键
  buttonSetShortPress(onShortPress); // 短按 = 切换模式
  brightnessBegin();    // 初始化亮度键（GPIO46），应用默认亮度档

  ringBootAnimation();  // 开机自检动画：确认灯珠都正常

  Serial.println("[运行] 就绪：短按 BOOT 键切换模式；wifi <ssid> <密码> 配置路由器");
}

// ----------------------------------------------------------------------------
// 主循环（初始化后无限循环执行）
// ----------------------------------------------------------------------------
void loop() {
  uint32_t now = millis(); // 本帧时间戳，各模块用它做限频/动画

  buttonTick(now);  // 检测 BOOT 键（模式切换）
  brightnessTick(now); // 检测亮度键（4 档亮度循环）
  consoleTick(now); // 处理串口命令 + 每秒上报信号

  if (sMode == MODE_RSSI) {
    // --- 信号强度模式：连接 + 测 RSSI ---
    meterTick(now);
    MeterView view = meterView();
    ringRender(now, view);                              // 灯环画信号刻度
    statusLedTick(now, view.busy, view.valid, view.valid); // 状态灯
  } else {
    // --- 信道占用模式：扫描 + 显示各信道 AP 数 ---
    chscanTick(now);
    uint8_t counts[WIFI_CHANNEL_COUNT]; // 把各信道 AP 数拷出来交给渲染
    for (int i = 0; i < WIFI_CHANNEL_COUNT; i++) counts[i] = chscanCount(i + 1);
    ringRenderChannels(counts, chscanChannelCount()); // 灯环画信道占用
    statusLedTick(now, false, true, false);           // LED1 慢呼吸=工作中，LED2 灭=未连接
  }

  delay(15); // 约 60 帧/秒，够灯环动画顺滑，也留时间给 WiFi 协议栈
}
