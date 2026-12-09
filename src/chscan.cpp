#include "chscan.h"

#include <WiFi.h>

#include "config.h"

// ============================================================================
// chscan.cpp —— 信道占用扫描的具体实现
// ============================================================================

// 每个信道的 AP 数量（下标 0 = 信道 1，下标 12 = 信道 13）
static uint8_t  sCounts[WIFI_CHANNEL_COUNT] = {0};
static uint32_t sLastScan = 0;    // 上次启动扫描的时间，用于限频
static bool     sScanning = false; // 是否有一轮异步扫描正在进行

// 最近一次扫描到的 AP 详情（名字/信道/强度），供串口 "channel N" 命令列出
static const uint8_t MAX_APS = 32; // 最多存 32 个 AP，一般环境够用
struct ApInfo {
  String  ssid;      // AP 名字
  uint8_t channel;   // 所在信道（1~13）
  int16_t rssi;      // 强度 dBm
};
static ApInfo  sAps[MAX_APS];
static uint8_t sApCount = 0; // 实际存了几个 AP

// ----------------------------------------------------------------------------
// 初始化：清空计数，让下一次 tick 立即启动扫描
// ----------------------------------------------------------------------------
void chscanBegin() {
  for (int i = 0; i < WIFI_CHANNEL_COUNT; i++) sCounts[i] = 0;
  sApCount = 0;    // 同时清空 AP 列表
  sLastScan = 0;    // 置 0 让第一次 tick 就满足"到时间了"的条件
  sScanning = false;
}

// ----------------------------------------------------------------------------
// 每帧：到时间启动扫描，扫描进行中则轮询结果并统计
// ----------------------------------------------------------------------------
void chscanTick(uint32_t now) {
  // --- 若正在扫描，轮询是否扫完 ---
  if (sScanning) {
    // scanComplete() 返回值：
    //   WIFI_SCAN_RUNNING(-1) = 还在扫
    //   WIFI_SCAN_FAILED(-2)  = 失败
    //   >= 0                  = 扫完，返回 AP 数量
    int16_t n = WiFi.scanComplete();
    if (n == WIFI_SCAN_RUNNING) return; // 还没扫完，下次 tick 再查（不阻塞）
    sScanning = false;

    if (n >= 0) {
      // 扫完了：先清空旧数据，再逐个 AP 累加信道计数 + 存下 AP 详情
      for (int i = 0; i < WIFI_CHANNEL_COUNT; i++) sCounts[i] = 0;
      sApCount = 0;
      for (int i = 0; i < n; i++) {
        int ch = WiFi.channel(i);               // 这个 AP 所在信道
        if (ch >= 1 && ch <= WIFI_CHANNEL_COUNT) {
          sCounts[ch - 1]++;                    // 信道 N -> 下标 N-1
        }
        // 顺便存下 AP 详情，供 "channel N" 命令列出（最多存 MAX_APS 个）
        if (sApCount < MAX_APS) {
          String name = WiFi.SSID(i);
          if (name.length() == 0) name = "(隐藏)"; // 隐藏 SSID 的网络没有名字
          sAps[sApCount].ssid    = name;
          sAps[sApCount].channel = (uint8_t)ch;
          sAps[sApCount].rssi    = (int16_t)WiFi.RSSI(i);
          sApCount++;
        }
      }
      WiFi.scanDelete(); // 释放扫描结果内存

      // 打印本次结果，方便对照灯环判断显示是否正确。
      // 颜色映射：0=灭 1=绿 2=黄绿 3=黄 4=橙 5+=红（见 ring.cpp occupancyColor）
      Serial.printf("[信道] 共 %d 个 AP: ", (int)n);
      for (int i = 0; i < WIFI_CHANNEL_COUNT; i++) {
        Serial.printf("%d:%d ", i + 1, sCounts[i]);
      }
      Serial.println();
    }
    return;
  }

  // --- 到时间了，启动一轮异步扫描（立即返回，不阻塞主循环） ---
  if (now - sLastScan >= CHANNEL_SCAN_PERIOD_MS) {
    sLastScan = now;
    WiFi.scanDelete(); // 清掉可能残留的旧扫描状态

    // 异步扫描：成功启动返回 WIFI_SCAN_RUNNING(-1)，失败返回 WIFI_SCAN_FAILED(-2)
    if (WiFi.scanNetworks(true, false) != WIFI_SCAN_FAILED) {
      sScanning = true; // 进入"轮询结果"阶段
    }
  }
}

// ----------------------------------------------------------------------------
// 查询某信道（1~13）上的 AP 数量
// ----------------------------------------------------------------------------
uint8_t chscanCount(uint8_t channel) {
  if (channel < 1 || channel > WIFI_CHANNEL_COUNT) return 0;
  return sCounts[channel - 1];
}

// ----------------------------------------------------------------------------
// 支持的信道数
// ----------------------------------------------------------------------------
uint8_t chscanChannelCount() {
  return WIFI_CHANNEL_COUNT;
}

// ----------------------------------------------------------------------------
// 最近一次扫描的 AP 详情访问器（供串口 "channel N" 命令列出某信道的 AP 名字）
// ----------------------------------------------------------------------------
uint8_t chscanApCount() {            // 最近一次扫描到的 AP 总数
  return sApCount;
}
String chscanApSsid(uint8_t i) {     // 第 i 个 AP 的名字（越界返回空串）
  return (i < sApCount) ? sAps[i].ssid : String("");
}
int16_t chscanApRssi(uint8_t i) {    // 第 i 个 AP 的强度
  return (i < sApCount) ? sAps[i].rssi : 0;
}
uint8_t chscanApChannel(uint8_t i) { // 第 i 个 AP 所在信道
  return (i < sApCount) ? sAps[i].channel : 0;
}
