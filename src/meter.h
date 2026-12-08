#pragma once

#include <Arduino.h>

// 测量引擎：模式切换、WiFi 扫描 / 连接、RSSI 平滑、AP 列表
enum MeterMode : uint8_t { MODE_SCAN = 0, MODE_STA = 1 };

// 给显示层用的只读快照
struct MeterView {
  MeterMode mode;
  bool scanning;   // WiFi 扫描进行中
  bool connecting; // 连接模式，正在连路由器
  bool noCreds;    // 连接模式，但没配置 WiFi
  bool valid;      // 有有效读数
  float rssi;      // 平滑后的 RSSI
};

// RSSI -> 0..1 的强度比例，显示和蓝牙共用
float meterQuality(int rssi);

void meterBegin();
void meterTick(uint32_t now);
MeterView meterView();

void meterSetMode(MeterMode m);
void meterRescan();        // 立即重新扫描 / 重连
void meterRequestScan();   // 请求扫一次，结果通过 meterOnScanDone 通知
void meterSetFilter(const String &f);
void meterSetCredentials(const String &ssid, const String &pass);
void meterOnScanDone(void (*handler)(bool ok));

const String &meterSsid();      // 连接模式配置的目标 SSID
String meterActiveSsid();       // 当前显示的 SSID
bool meterStaConnected();

uint8_t meterApCount();
String meterApSsid(uint8_t i);
int meterApRssi(uint8_t i);
uint8_t meterApChannel(uint8_t i);
