#include "console.h"

#include <math.h>

#include "config.h"
#include "meter.h"

static void printHelp() {
  Serial.println();
  Serial.println("=== WiFi 信号强度检测器 ===");
  Serial.println("  mode scan|sta      切换测量模式");
  Serial.println("  rescan             立即重新扫描 / 重连");
  Serial.println("  wifi <ssid> <pass> 设置目标路由器并连接（保存到 NVS）");
  Serial.println("  filter [文本]      只看名字含该文本的 AP，不带参数则清除");
  Serial.println("  list               列出最近扫描到的最强 3 个 AP");
  Serial.println("  help               显示本帮助");
  Serial.println("按键: 短按切换模式, 长按立即重扫/重连");
  Serial.println();
}

static void printTopList() {
  uint8_t n = meterApCount();
  if (n > 16) n = 16;
  if (n == 0) {
    Serial.println("还没有扫描结果");
    return;
  }

  struct Item {
    String ssid;
    int rssi;
    uint8_t ch;
  };
  Item items[16];
  for (uint8_t i = 0; i < n; i++) {
    items[i].ssid = meterApSsid(i);
    items[i].rssi = meterApRssi(i);
    items[i].ch = meterApChannel(i);
  }
  for (uint8_t i = 1; i < n; i++) { // 按 RSSI 从强到弱
    Item v = items[i];
    int j = (int)i - 1;
    while (j >= 0 && items[j].rssi < v.rssi) {
      items[j + 1] = items[j];
      j--;
    }
    items[j + 1] = v;
  }

  Serial.println("最近扫描：");
  for (uint8_t i = 0; i < n && i < 3; i++) {
    Serial.printf("  %d. %-24s %d dBm  ch%d\n",
                  i + 1, items[i].ssid.c_str(), items[i].rssi, items[i].ch);
  }
}

static void processCommand(String line) {
  int sp = line.indexOf(' ');
  String cmd = (sp < 0) ? line : line.substring(0, sp);
  String arg = (sp < 0) ? "" : line.substring(sp + 1);
  arg.trim();
  cmd.toLowerCase();

  if (cmd == "mode") {
    MeterMode m;
    if (arg.startsWith("scan") || arg == "0") {
      m = MODE_SCAN;
    } else if (arg.startsWith("sta") || arg == "1") {
      m = MODE_STA;
    } else {
      Serial.println("用法: mode scan | mode sta");
      return;
    }
    meterSetMode(m);
    Serial.printf("[命令] 模式 -> %s\n", m == MODE_SCAN ? "扫描" : "连接");
  } else if (cmd == "rescan") {
    meterRescan();
    Serial.println("[命令] 已触发重新测量");
  } else if (cmd == "wifi") {
    int sp2 = arg.indexOf(' ');
    if (sp2 < 0) {
      Serial.println("用法: wifi <ssid> <password>");
      return;
    }
    String ssid = arg.substring(0, sp2);
    String pass = arg.substring(sp2 + 1);
    pass.trim();
    meterSetCredentials(ssid, pass);
    Serial.printf("[命令] 已保存 WiFi: %s\n", ssid.c_str());
  } else if (cmd == "filter") {
    meterSetFilter(arg);
    if (arg.length()) {
      Serial.printf("[命令] 只看 SSID 含 \"%s\" 的 AP\n", arg.c_str());
    } else {
      Serial.println("[命令] 已清除 SSID 过滤");
    }
  } else if (cmd == "list") {
    printTopList();
  } else if (cmd == "help" || cmd == "?") {
    printHelp();
  } else {
    Serial.printf("未知命令: %s\n", cmd.c_str());
    printHelp();
  }
}

static void handleSerial() {
  static String line;
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\n' || c == '\r') {
      if (line.length()) {
        line.trim();
        if (line.length()) processCommand(line);
        line = "";
      }
    } else if (line.length() < 120) {
      line += c;
    }
  }
}

static void report(uint32_t now) {
  static uint32_t last = 0;
  if (now - last < 1000) return;
  last = now;

  MeterView v = meterView();
  const char *tag = (v.mode == MODE_SCAN) ? "[扫描]" : "[连接]";

  if (v.mode == MODE_STA) {
    if (!meterStaConnected()) {
      Serial.printf("%s 未连接 (%s)\n", tag, meterSsid().c_str());
      return;
    }
  } else if (!v.valid) {
    Serial.printf("%s %s\n", tag, v.scanning ? "正在扫描..." : "未发现 AP");
    return;
  }

  float q = meterQuality((int)lroundf(v.rssi));
  Serial.printf("%s %-24s RSSI %4d dBm (平滑 %6.1f)  强度 %3d%%  %2d/%d 格\n",
                tag, meterActiveSsid().c_str(), (int)lroundf(v.rssi), v.rssi,
                (int)(q * 100.0f), (int)lroundf(q * LED_COUNT), LED_COUNT);
}

void consoleBegin() {
  printHelp();
}

void consoleTick(uint32_t now) {
  handleSerial();
  report(now);
}
