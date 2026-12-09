#pragma once

#include <Arduino.h>

// ============================================================================
// meter.h —— WiFi 连接与信号强度测量模块
// ----------------------------------------------------------------------------
// 职责：负责「连上目标路由器 → 连续读 WiFi.RSSI() → 平滑 → 提供给显示层」。
// 这是整个项目的核心数据来源，其余模块（灯环、状态灯、串口）都只读它产出的
// MeterView 结构，不直接碰 WiFi。
//
// 工作流程：
//   1. meterBegin()        初始化 WiFi、加载已保存的凭据并开始连接
//   2. meterTick(now)      每帧调用：检测连接状态、读 RSSI 并平滑、断线重连
//   3. meterView()         取当前状态（灯环/状态灯/串口都用它渲染）
//   4. meterSetWifi(ssid)  串口命令 wifi <ssid> <密码> 触发，保存并重连
// ============================================================================

// 一帧的状态快照：把「连接 + 信号」打包成一个结构，显示层一次取走。
struct MeterView {
  bool busy;      // 正在连接中（已配置目标但还没连上）——灯环跑马灯、状态灯快闪
  bool valid;     // 已连接、有有效 RSSI 读数——灯环显示刻度
  int16_t rssi;   // 平滑后的连接强度（dBm，负数，例如 -46）
  String ssid;    // 当前连接的 AP 名字（未连接时为空）
};

// RSSI -> 0..1 的强度比例。显示层共用，保证灯环和串口百分比一致。
// 映射规则见 config.h 的 RSSI_MIN / RSSI_MAX。
float meterQuality(int rssi);

// 初始化：加载 NVS 里保存的凭据，WiFi 切到 STA 模式，若已配置则发起连接。
// 在 setup() 里调用一次。
void meterBegin();

// 每帧调用（传当前 millis()）：
//   - 连接成功时：每 200ms 读一次 WiFi.RSSI() 并做 EMA 平滑
//   - 断开时：清空读数，并且每隔 5 秒尝试重连一次
void meterTick(uint32_t now);

// 设置目标路由器并立即重连。会同时把凭据写入 NVS（掉电不丢）。
// 由串口命令 "wifi <ssid> <密码>" 调用。
void meterSetWifi(const String &ssid, const String &pass);

// 暂停连接（切到「信道扫描」模式时调用）：断开 WiFi、清空读数、停止重连。
void meterPause();

// 恢复连接（切回「信号强度」模式时调用）：重新连接目标路由器。
void meterResume();

// 取当前状态快照，供显示层渲染。
MeterView meterView();
