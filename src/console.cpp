#include "console.h"

#include <WiFi.h>
#include <math.h>

#include "config.h"
#include "meter.h"
#include "chscan.h"

// ============================================================================
// console.cpp —— 串口命令解析与状态上报
// ============================================================================

// ----------------------------------------------------------------------------
// 打印帮助
// ----------------------------------------------------------------------------
static void printHelp() {
  Serial.println();
  Serial.println("=== WiFi 信号强度检测器 ===");
  Serial.println("  wifi <ssid> <密码>   设置目标路由器并连接（存 NVS，掉电不丢）");
  Serial.println("  list                 扫描列出附近的 WiFi（约 1~2 秒）");
  Serial.println("  channel <1~13>       列出最近一次扫描中某信道上的 AP 名字");
  Serial.println("  help                 显示本帮助");
  Serial.println();
}

// ----------------------------------------------------------------------------
// "list" 命令：同步扫描附近 WiFi，按信号从强到弱列出前 16 个
// ----------------------------------------------------------------------------
static void listAps() {
  Serial.println("[扫描] 开始（约 1~2 秒）...");
  // 同步扫描：阻塞约 1~2 秒，返回 AP 数量。
  // 现在没有蓝牙了，不存在 WiFi/BLE 抢射频的共存问题，可以直接用同步扫描。
  int n = WiFi.scanNetworks(false, false);
  // n < 0 表示失败（-2）或已有扫描在进行（-1，例如信道模式正在异步扫描）
  if (n < 0) {
    Serial.println("[扫描] 失败（可能已有扫描在进行，稍后再试）");
    return;
  }

  // 用插入排序按 RSSI 从强到弱排（只排前 16 个，够用）
  const int MAX = 16;
  int idx[MAX];
  int cnt = (n < MAX) ? n : MAX;
  for (int i = 0; i < cnt; i++) idx[i] = i;
  for (int i = 1; i < cnt; i++) {
    int v = idx[i];
    int j = i - 1;
    while (j >= 0 && WiFi.RSSI(idx[j]) < WiFi.RSSI(v)) { // RSSI 越大越强
      idx[j + 1] = idx[j];
      j--;
    }
    idx[j + 1] = v;
  }

  Serial.printf("[扫描] 完成，附近 %d 个 AP：\n", n);
  for (int i = 0; i < cnt; i++) {
    int k = idx[i];
    String name = WiFi.SSID(k);
    if (name.length() == 0) name = "(隐藏)"; // 隐藏 SSID 的网络没有名字
    Serial.printf("  %2d. %-24s %4d dBm  ch%d\n",
                  i + 1, name.c_str(), (int)WiFi.RSSI(k), (int)WiFi.channel(k));
  }
  WiFi.scanDelete(); // 释放扫描结果占用的内存
}

// ----------------------------------------------------------------------------
// "channel N" 命令：列出最近一次扫描中，落在指定信道上的所有 AP 名字和强度
// 注意：数据来自信道扫描模式（chscan 模块）最近一次扫描的缓存，不是现场扫描。
// ----------------------------------------------------------------------------
static void listChannelAps(const String& arg) {
  int ch = arg.toInt(); // 非数字会得到 0，下面会拒绝
  if (ch < 1 || ch > (int)chscanChannelCount()) {
    Serial.printf("用法: channel <1~%d>\n", (int)chscanChannelCount());
    return;
  }

  // 遍历缓存，挑出信道等于 ch 的 AP
  uint8_t n = chscanApCount();
  int found = 0;
  Serial.printf("[信道 %d] 最近一次扫描结果：\n", ch);
  for (uint8_t i = 0; i < n; i++) {
    if (chscanApChannel(i) != ch) continue;
    Serial.printf("  %-24s %4d dBm\n",
                  chscanApSsid(i).c_str(), (int)chscanApRssi(i));
    found++;
  }
  if (found == 0) {
    Serial.println("  （该信道上没有 AP，或还没扫过——请先切到信道模式等一轮扫描）");
  } else {
    Serial.printf("  共 %d 个 AP\n", found);
  }
}

// ----------------------------------------------------------------------------
// 解析并执行一条完整命令（行已去首尾空白）
// ----------------------------------------------------------------------------
static void processCommand(String line) {
  // 拆出命令和参数：第一个空格前是命令，后面是参数
  int sp = line.indexOf(' ');
  String cmd = (sp < 0) ? line : line.substring(0, sp);
  String arg = (sp < 0) ? "" : line.substring(sp + 1);
  arg.trim();
  cmd.toLowerCase(); // 命令大小写不敏感

  if (cmd == "wifi") {
    // wifi 的参数是 "ssid 密码"，还要再拆一次
    int sp2 = arg.indexOf(' ');
    if (sp2 < 0) {
      Serial.println("用法: wifi <ssid> <密码>");
      return;
    }
    String ssid = arg.substring(0, sp2);
    String pass = arg.substring(sp2 + 1);
    pass.trim();
    meterSetWifi(ssid, pass); // 交给 meter 模块：保存 + 重连
  } else if (cmd == "list") {
    listAps();
  } else if (cmd == "channel" || cmd == "ch") {
    listChannelAps(arg);
  } else if (cmd == "help" || cmd == "?") {
    printHelp();
  } else {
    Serial.printf("未知命令: %s\n", cmd.c_str());
    printHelp();
  }
}

// ----------------------------------------------------------------------------
// 从串口逐字符读取，攒成一行（遇到 \n 或 \r 算一行），交给 processCommand
// ----------------------------------------------------------------------------
static void handleSerial() {
  static String line; // 当前正在攒的行（跨多次调用保留）
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\n' || c == '\r') {
      // 行结束：去掉首尾空白后执行
      if (line.length()) {
        line.trim();
        if (line.length()) processCommand(line);
        line = "";
      }
    } else if (line.length() < 120) {
      line += c; // 行太长就丢弃，防止恶意/异常输入撑爆内存
    }
  }
}

// ----------------------------------------------------------------------------
// 定时上报：已连接时每 1 秒打印一次当前信号强度
// ----------------------------------------------------------------------------
static void report(uint32_t now) {
  static uint32_t last = 0;
  if (now - last < 1000) return; // 每秒最多一次
  last = now;

  MeterView v = meterView();
  if (!v.valid) return; // 未连接时静默，灯环的蓝色呼吸已足够指示状态

  float q = meterQuality((int)v.rssi);
  Serial.printf("[信号] %-24s RSSI %4d dBm  强度 %3d%%  %2d/%d 格\n",
                v.ssid.c_str(), v.rssi,
                (int)(q * 100.0f), (int)lroundf(q * LED_COUNT), LED_COUNT);
}

// ----------------------------------------------------------------------------
// 初始化：打印帮助
// ----------------------------------------------------------------------------
void consoleBegin() {
  printHelp();
}

// ----------------------------------------------------------------------------
// 每帧：处理输入 + 定时上报
// ----------------------------------------------------------------------------
void consoleTick(uint32_t now) {
  handleSerial();
  report(now);
}
