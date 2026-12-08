// ESP32 + 24 x WS2812 环形 WiFi 信号强度检测器
//
// 两种模式：
//   MODE_SCAN  周期扫描周围 AP，显示最强 AP（或 SSID_FILTER 匹配的 AP）的 RSSI
//   MODE_STA   连接到指定路由器，显示本机到该路由器的 RSSI
//
// 短按 BOOT 键切换模式，长按（>0.8s）立即重新扫描 / 重连。
// 串口 115200 也可以控制，见 printHelp()。

#include <Arduino.h>
#include <WiFi.h>
#include <Adafruit_NeoPixel.h>
#include <Preferences.h>
#include <NimBLEDevice.h>
#include <math.h>

#include "config.h"

enum Mode : uint8_t { MODE_SCAN = 0, MODE_STA = 1 };

static Adafruit_NeoPixel strip(LED_COUNT, LED_PIN, NEO_GRB + NEO_KHZ800);
static Preferences prefs;

static Mode mode = MODE_SCAN;

static String staSsid;
static String staPass;
static String ssidFilter;
static uint32_t staBeginMs = 0;

static float smoothRssi = RSSI_MIN;
static bool rssiValid = false;
static uint32_t rssiTime = 0;
static String activeSsid = "";

static float peakLevel = 0.0f;
static uint32_t peakTimeMs = 0;
static uint32_t peakDropMs = 0;

static bool scanBusy = false;
static uint32_t lastScanMs = 0;
static uint32_t scanAllowedAt = 0;

static const uint8_t TOP_N = 3;
static String topName[TOP_N];
static int16_t topRssi[TOP_N];

// 最近一次扫描的完整结果，供蓝牙客户端使用
static const uint8_t MAX_AP = 16;
struct ApEntry {
  String ssid;
  int16_t rssi;
  uint8_t ch;
};
static ApEntry apList[MAX_AP];
static uint8_t apCount = 0;

// 蓝牙
static volatile bool bleConnected = false;
static volatile bool bleScanReq = false;
static bool bleMonitor = false;

// 定义在文件后面的蓝牙部分，扫描部分需要用到
static void bleSend(const String &payload);
static String buildScanJson();

// ---------------------------------------------------------------- 灯环基础

// 逻辑位置 -> 实际灯珠编号（处理环的方向和起始角度）
static int physIndex(int logical) {
  int idx = RING_CLOCKWISE ? logical : (LED_COUNT - logical) % LED_COUNT;
  idx = (idx + (RING_START_DEG * LED_COUNT) / 360) % LED_COUNT;
  if (idx < 0) idx += LED_COUNT;
  return idx;
}

static uint32_t scaleColor(uint32_t c, uint8_t f) {
  uint8_t r = (c >> 16) & 0xFF;
  uint8_t g = (c >> 8) & 0xFF;
  uint8_t b = c & 0xFF;
  return strip.Color((r * f) / 255, (g * f) / 255, (b * f) / 255);
}

static uint32_t blendColor(uint32_t a, uint32_t b, uint8_t t) {
  int ar = (a >> 16) & 0xFF, ag = (a >> 8) & 0xFF, ab = a & 0xFF;
  int br = (b >> 16) & 0xFF, bg = (b >> 8) & 0xFF, bb = b & 0xFF;
  return strip.Color(ar + (br - ar) * t / 255,
                     ag + (bg - ag) * t / 255,
                     ab + (bb - ab) * t / 255);
}

// 红(弱) -> 黄 -> 绿(强)
static uint32_t qualityColor(float q) {
  q = constrain(q, 0.0f, 1.0f);
  return strip.ColorHSV((uint16_t)(q * 21845.0f), 255, 255);
}

// ---------------------------------------------------------------- 测量数据

static float qualityFromRssi(int rssi) {
  if (rssi >= RSSI_MAX) return 1.0f;
  if (rssi <= RSSI_MIN) return 0.0f;
  return (float)(rssi - RSSI_MIN) / (float)(RSSI_MAX - RSSI_MIN);
}

static void pushRssi(int rssi, const String &name) {
  if (!rssiValid) {
    smoothRssi = (float)rssi;
  } else {
    smoothRssi += SMOOTH_ALPHA * ((float)rssi - smoothRssi);
  }
  smoothRssi = constrain(smoothRssi, (float)RSSI_MIN, (float)RSSI_MAX);
  rssiValid = true;
  rssiTime = millis();
  activeSsid = name;
}

// ---------------------------------------------------------------- 灯环绘制

static void drawComet(uint32_t color, uint32_t now) {
  const float head = fmodf((float)now * 0.30f, 360.0f); // 0.3 度/ms，约 1.2 秒一圈
  const float tail = 110.0f;
  for (int p = 0; p < LED_COUNT; p++) {
    float ang = (float)p * (360.0f / LED_COUNT);
    float d = head - ang;
    while (d < 0) d += 360.0f;
    if (d >= tail) continue;
    float f = 1.0f - d / tail;
    uint8_t v = (uint8_t)(255.0f * f * f);
    strip.setPixelColor(physIndex(p), scaleColor(color, v));
  }
}

static void drawNoSignal(uint32_t now) {
  float pulse = 0.35f + 0.65f * (0.5f + 0.5f * sinf((float)now / 420.0f));
  uint8_t v = (uint8_t)(90.0f * pulse);
  for (int p = 0; p < LED_COUNT; p++) {
    strip.setPixelColor(physIndex(p), strip.Color(v, 0, 0));
  }
}

static void updatePeak(float q, uint32_t now) {
  float lv = q * LED_COUNT;
  if (lv >= peakLevel - 0.01f) {
    peakLevel = lv;
    peakTimeMs = now;
  } else if (now - peakTimeMs > PEAK_HOLD_MS) {
    if (now - peakDropMs >= PEAK_DECAY_MS) {
      peakDropMs = now;
      peakLevel -= 1.0f;
      if (peakLevel < lv) peakLevel = lv;
    }
  }
}

static void drawMeter(float q, uint32_t now) {
  const float levelF = q * LED_COUNT;
  int level = (int)lroundf(levelF);
  if (level > LED_COUNT) level = LED_COUNT;

  // 暗底环，让刻度在暗处也能看见
  for (int p = 0; p < LED_COUNT; p++) {
    strip.setPixelColor(physIndex(p), strip.Color(0, 0, 70));
  }

  // 已经点亮的部分：从头到尾 红->黄->绿
  for (int p = 0; p < level; p++) {
    float f = (LED_COUNT > 1) ? (float)p / (float)(LED_COUNT - 1) : 1.0f;
    strip.setPixelColor(physIndex(p), qualityColor(f));
  }

  // 针尖：偏白 + 呼吸
  if (level > 0) {
    float breath = 0.78f + 0.22f * sinf((float)now / 260.0f);
    uint32_t tip = blendColor(qualityColor(q), strip.Color(255, 255, 255), 150);
    strip.setPixelColor(physIndex(level - 1), scaleColor(tip, (uint8_t)(255.0f * breath)));
  }

  // 峰值指针
  if (peakLevel > levelF + 0.6f) {
    int pi = (int)lroundf(peakLevel);
    if (pi >= LED_COUNT) pi = LED_COUNT - 1;
    strip.setPixelColor(physIndex(pi), strip.Color(90, 90, 90));
  }
}

static void render(uint32_t now) {
  strip.clear();

  if (mode == MODE_SCAN) {
    if (scanBusy && !rssiValid) {
      drawComet(strip.Color(0, 60, 255), now); // 首次扫描
    } else if (!rssiValid) {
      drawNoSignal(now);
    } else {
      float q = qualityFromRssi((int)lroundf(smoothRssi));
      updatePeak(q, now);
      drawMeter(q, now);
    }
  } else {
    if (staSsid.length() == 0) {
      drawNoSignal(now);
    } else if (WiFi.status() != WL_CONNECTED) {
      drawComet(strip.Color(255, 120, 0), now); // 连接中
    } else if (!rssiValid) {
      drawNoSignal(now);
    } else {
      float q = qualityFromRssi((int)lroundf(smoothRssi));
      updatePeak(q, now);
      drawMeter(q, now);
    }
  }

  strip.show();
}

// ---------------------------------------------------------------- 扫描模式

static void startScan() {
  if (scanBusy) return;
  WiFi.scanDelete();
  int16_t r = WiFi.scanNetworks(true, false); // 异步，不阻塞动画
  lastScanMs = millis();
  if (r == WIFI_SCAN_FAILED) {
    scanBusy = false;
    return;
  }
  scanBusy = true;
}

static void processScan(int n) {
  int best = -127;
  String bestName = "";
  for (uint8_t i = 0; i < TOP_N; i++) {
    topName[i] = "";
    topRssi[i] = -127;
  }
  apCount = 0;

  for (int i = 0; i < n; i++) {
    String name = WiFi.SSID(i);
    if (name.length() == 0) continue;
    int rssi = WiFi.RSSI(i);

    // 完整结果留给蓝牙客户端（不受 SSID 过滤影响）
    if (apCount < MAX_AP) {
      apList[apCount].ssid = name;
      apList[apCount].rssi = (int16_t)rssi;
      apList[apCount].ch = (uint8_t)WiFi.channel(i);
      apCount++;
    }

    if (ssidFilter.length() && name.indexOf(ssidFilter) < 0) continue;

    bool seen = false;
    for (uint8_t k = 0; k < TOP_N; k++) {
      if (topName[k] == name) seen = true;
    }
    if (!seen) {
      for (uint8_t k = 0; k < TOP_N; k++) {
        if (rssi > topRssi[k]) {
          for (int m = TOP_N - 1; m > (int)k; m--) {
            topRssi[m] = topRssi[m - 1];
            topName[m] = topName[m - 1];
          }
          topRssi[k] = (int16_t)rssi;
          topName[k] = name;
          break;
        }
      }
    }

    if (rssi > best) {
      best = rssi;
      bestName = name;
    }
  }

  // 连接模式下的扫描只为蓝牙列表服务，不能顶掉当前路由器的读数
  if (best == -127) {
    if (mode == MODE_SCAN) {
      rssiValid = false;
      activeSsid = "";
    }
    return;
  }
  if (mode == MODE_SCAN) pushRssi(best, bestName);
}

static void pollScan() {
  if (!scanBusy) return;
  int16_t n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING) return;
  scanBusy = false;
  if (n == WIFI_SCAN_FAILED) {
    if (mode == MODE_SCAN) rssiValid = false;
    if (bleScanReq) {
      bleScanReq = false;
      bleSend("{\"t\":\"err\",\"msg\":\"scan failed\"}");
    }
    return;
  }
  processScan(n);
  WiFi.scanDelete();

  if (bleScanReq) {
    bleScanReq = false;
    bleSend(buildScanJson());
  }
}

// ---------------------------------------------------------------- 连接模式

static void pollSta(uint32_t now) {
  if (staSsid.length() == 0) return;

  if (WiFi.status() == WL_CONNECTED) {
    int rssi = WiFi.RSSI();
    if (rssi < 0) pushRssi(rssi, WiFi.SSID());
    staBeginMs = now;
  } else {
    if (rssiValid && now - rssiTime > 5000) rssiValid = false;
    if (now - staBeginMs > 15000) {
      Serial.printf("[连接] 重连 %s ...\n", staSsid.c_str());
      WiFi.disconnect();
      WiFi.begin(staSsid.c_str(), staPass.c_str());
      staBeginMs = now;
    }
  }
}

// ---------------------------------------------------------------- 模式切换

static void applyMode() {
  peakLevel = 0.0f;
  rssiValid = false;
  activeSsid = "";
  smoothRssi = RSSI_MIN;

  if (mode == MODE_SCAN) {
    WiFi.disconnect(false, false);
    WiFi.scanDelete();
    scanBusy = false;
    scanAllowedAt = millis() + 400;
    lastScanMs = millis() - SCAN_PERIOD_MS;
  } else {
    WiFi.scanDelete();
    scanBusy = false;
    if (staSsid.length()) {
      WiFi.begin(staSsid.c_str(), staPass.c_str());
      staBeginMs = millis();
    } else {
      Serial.println("[连接] 未配置 WiFi，请发送: wifi <ssid> <password>");
    }
  }
}

// ---------------------------------------------------------------- 串口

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

static void processCommand(String line);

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

// ---------------------------------------------------------------- 按键

static void pollButton(uint32_t now) {
  static bool prev = HIGH;
  static uint32_t tChange = 0;
  static uint32_t tDown = 0;

  bool v = digitalRead(BUTTON_PIN);
  if (v == prev || now - tChange < 25) return;
  tChange = now;
  prev = v;

  bool pressed = BUTTON_ACTIVE_LOW ? (v == LOW) : (v == HIGH);
  if (pressed) {
    tDown = now;
    return;
  }

  if (now - tDown >= 800) {
    if (mode == MODE_STA) {
      Serial.println("[长按] 重新连接");
      WiFi.disconnect();
      if (staSsid.length()) WiFi.begin(staSsid.c_str(), staPass.c_str());
      staBeginMs = now;
      rssiValid = false;
    } else {
      Serial.println("[长按] 重新扫描");
      lastScanMs = now - SCAN_PERIOD_MS;
      rssiValid = false;
    }
  } else {
    mode = (mode == MODE_SCAN) ? MODE_STA : MODE_SCAN;
    Serial.printf("[按键] 模式 -> %s\n", mode == MODE_SCAN ? "扫描" : "连接");
    applyMode();
  }
}

// ---------------------------------------------------------------- 串口命令实现

static void processCommand(String line) {
  int sp = line.indexOf(' ');
  String cmd = (sp < 0) ? line : line.substring(0, sp);
  String arg = (sp < 0) ? "" : line.substring(sp + 1);
  arg.trim();
  cmd.toLowerCase();

  if (cmd == "mode") {
    if (arg.startsWith("scan") || arg == "0") {
      mode = MODE_SCAN;
    } else if (arg.startsWith("sta") || arg == "1") {
      mode = MODE_STA;
    } else {
      Serial.println("用法: mode scan | mode sta");
      return;
    }
    Serial.printf("[命令] 模式 -> %s\n", mode == MODE_SCAN ? "扫描" : "连接");
    applyMode();
  } else if (cmd == "rescan") {
    if (mode == MODE_SCAN) {
      lastScanMs = millis() - SCAN_PERIOD_MS;
      rssiValid = false;
    } else {
      WiFi.disconnect();
      if (staSsid.length()) WiFi.begin(staSsid.c_str(), staPass.c_str());
      staBeginMs = millis();
      rssiValid = false;
    }
    Serial.println("[命令] 已触发重新测量");
  } else if (cmd == "wifi") {
    int sp2 = arg.indexOf(' ');
    if (sp2 < 0) {
      Serial.println("用法: wifi <ssid> <password>");
      return;
    }
    String s = arg.substring(0, sp2);
    String p = arg.substring(sp2 + 1);
    p.trim();
    staSsid = s;
    staPass = p;
    prefs.putString("ssid", s);
    prefs.putString("pass", p);
    Serial.printf("[命令] 已保存 WiFi: %s\n", s.c_str());
    if (mode != MODE_STA) mode = MODE_STA;
    applyMode();
  } else if (cmd == "filter") {
    ssidFilter = arg;
    if (ssidFilter.length()) {
      Serial.printf("[命令] 只看 SSID 含 \"%s\" 的 AP\n", ssidFilter.c_str());
    } else {
      Serial.println("[命令] 已清除 SSID 过滤");
    }
    rssiValid = false;
  } else if (cmd == "list") {
    Serial.println("最近扫描：");
    for (uint8_t i = 0; i < TOP_N; i++) {
      if (topRssi[i] > -127) {
        Serial.printf("  %d. %-24s %d dBm\n", i + 1, topName[i].c_str(), topRssi[i]);
      }
    }
  } else if (cmd == "help" || cmd == "?") {
    printHelp();
  } else {
    Serial.printf("未知命令: %s\n", cmd.c_str());
    printHelp();
  }
}

// ---------------------------------------------------------------- 蓝牙 (BLE)

// 自定义 GATT 服务：CMD 收命令，DATA 推 JSON 行
static const char *BLE_NAME     = "WIFI-Meter";
static const char *UUID_SERVICE = "0000ffe0-0000-1000-8000-00805f9b34fb";
static const char *UUID_CMD     = "0000ffe1-0000-1000-8000-00805f9b34fb";
static const char *UUID_DATA    = "0000ffe2-0000-1000-8000-00805f9b34fb";

static NimBLEServer *bleServer = nullptr;
static NimBLECharacteristic *bleData = nullptr;

// BLE 回调跑在蓝牙任务里，命令只做搬运，真正执行交给主循环
static char blePending[96];
static volatile bool blePendingFlag = false;
static portMUX_TYPE bleMux = portMUX_INITIALIZER_UNLOCKED;

static String jsonEscape(const String &in) {
  String o;
  o.reserve(in.length() + 4);
  for (size_t i = 0; i < in.length(); i++) {
    char c = in[i];
    if (c == '"' || c == '\\') o += '\\';
    o += c;
  }
  return o;
}

static String buildScanJson() {
  int idx[MAX_AP];
  for (uint8_t i = 0; i < apCount; i++) idx[i] = i;
  for (uint8_t i = 1; i < apCount; i++) { // 按 RSSI 从强到弱插入排序
    int v = idx[i];
    int j = (int)i - 1;
    while (j >= 0 && apList[idx[j]].rssi < apList[v].rssi) {
      idx[j + 1] = idx[j];
      j--;
    }
    idx[j + 1] = v;
  }

  String s = "{\"t\":\"scan\",\"n\":[";
  for (uint8_t i = 0; i < apCount; i++) {
    const ApEntry &a = apList[idx[i]];
    if (i) s += ',';
    s += "[\"" + jsonEscape(a.ssid) + "\"," + String(a.rssi) + "," + String(a.ch) + "]";
  }
  s += "]}";
  return s;
}

static String buildInfoJson() {
  float q = rssiValid ? qualityFromRssi((int)lroundf(smoothRssi)) : 0.0f;
  String s = "{\"t\":\"info\",\"m\":\"";
  s += (mode == MODE_SCAN) ? "scan" : "sta";
  s += "\",\"ok\":";
  s += rssiValid ? "1" : "0";
  s += ",\"conn\":";
  s += (mode == MODE_STA && WiFi.status() == WL_CONNECTED) ? "1" : "0";
  s += ",\"ssid\":\"" + jsonEscape(activeSsid) + "\"";
  s += ",\"rssi\":" + String((int)lroundf(smoothRssi));
  s += ",\"q\":" + String((int)(q * 100.0f + 0.5f));
  s += ",\"lvl\":" + String((int)lroundf(q * LED_COUNT));
  s += "}";
  return s;
}

// 每条 JSON 以 \n 结尾；按 20 字节切片通知，客户端负责拼包
static void bleSend(const String &payload) {
  if (!bleConnected || bleData == nullptr) return;
  String s = payload;
  s += '\n';

  const size_t CHUNK = 20;
  for (size_t i = 0; i < s.length(); i += CHUNK) {
    size_t n = s.length() - i;
    if (n > CHUNK) n = CHUNK;
    bleData->setValue((const uint8_t *)s.c_str() + i, n);
    bleData->notify();
    delay(8); // 给协议栈留出排队时间，否则连续通知会被丢
  }
}

static void bleHandleLine(String line) {
  line.trim();
  if (!line.length()) return;

  int sp = line.indexOf(' ');
  String cmd = (sp < 0) ? line : line.substring(0, sp);
  String arg = (sp < 0) ? "" : line.substring(sp + 1);
  arg.trim();
  cmd.toLowerCase();

  if (cmd == "scan") {
    bleScanReq = true;
  } else if (cmd == "info") {
    bleSend(buildInfoJson());
  } else if (cmd == "monitor") {
    bleMonitor = (arg.equalsIgnoreCase("on") || arg == "1");
    bleSend(bleMonitor ? "{\"t\":\"ack\",\"msg\":\"monitor on\"}"
                       : "{\"t\":\"ack\",\"msg\":\"monitor off\"}");
  } else if (cmd == "filter") {
    ssidFilter = arg;
    rssiValid = false;
    bleSend("{\"t\":\"ack\",\"msg\":\"filter\"}");
  } else if (cmd == "mode") {
    if (arg.startsWith("scan") || arg == "0") {
      mode = MODE_SCAN;
    } else if (arg.startsWith("sta") || arg == "1") {
      mode = MODE_STA;
    }
    applyMode();
    bleSend("{\"t\":\"ack\",\"msg\":\"mode\"}");
  } else {
    bleSend("{\"t\":\"err\",\"msg\":\"unknown\"}");
  }
}

class BleServerCallbacks : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer *s) override {
    bleConnected = true;
    Serial.println("[BLE] 客户端已连接");
  }

  void onDisconnect(NimBLEServer *s) override {
    bleConnected = false;
    bleMonitor = false;
    bleScanReq = false;
    Serial.println("[BLE] 客户端断开，继续广播");
    NimBLEDevice::startAdvertising();
  }
};

class BleCmdCallbacks : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic *c) override {
    std::string v = c->getValue();
    if (v.empty()) return;

    portENTER_CRITICAL(&bleMux);
    size_t n = v.size();
    if (n > sizeof(blePending) - 1) n = sizeof(blePending) - 1;
    memcpy(blePending, v.data(), n);
    blePending[n] = 0;
    blePendingFlag = true;
    portEXIT_CRITICAL(&bleMux);
  }
};

static void bleBegin() {
  NimBLEDevice::init(BLE_NAME);
  NimBLEDevice::setMTU(185);

  bleServer = NimBLEDevice::createServer();
  bleServer->setCallbacks(new BleServerCallbacks());

  NimBLEService *svc = bleServer->createService(UUID_SERVICE);
  NimBLECharacteristic *cmd = svc->createCharacteristic(
      UUID_CMD, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR);
  cmd->setCallbacks(new BleCmdCallbacks());
  bleData = svc->createCharacteristic(UUID_DATA, NIMBLE_PROPERTY::NOTIFY);
  svc->start();

  NimBLEAdvertising *adv = NimBLEDevice::getAdvertising();
  adv->addServiceUUID(svc->getUUID()); // 广播里必须带服务 UUID，否则浏览器搜不到
  adv->start();
  Serial.printf("[BLE] 广播中，设备名 %s\n", BLE_NAME);
}

// 主循环里执行 BLE 命令、周期上报读数
static void blePump(uint32_t now) {
  static uint32_t lastInfo = 0;

  char tmp[sizeof(blePending)];
  bool have = false;
  portENTER_CRITICAL(&bleMux);
  if (blePendingFlag) {
    memcpy(tmp, blePending, sizeof(tmp));
    blePendingFlag = false;
    have = true;
  }
  portEXIT_CRITICAL(&bleMux);
  if (have) bleHandleLine(String(tmp));

  if (bleMonitor && bleConnected && now - lastInfo >= 1000) {
    lastInfo = now;
    bleSend(buildInfoJson());
  }
}

// ---------------------------------------------------------------- 上报

static void report(uint32_t now) {
  static uint32_t last = 0;
  if (now - last < 1000) return;
  last = now;

  const char *tag = (mode == MODE_SCAN) ? "[扫描]" : "[连接]";

  if (mode == MODE_STA) {
    if (WiFi.status() != WL_CONNECTED) {
      Serial.printf("%s 未连接 (%s)\n", tag, staSsid.c_str());
      return;
    }
  } else if (!rssiValid) {
    Serial.printf("%s %s\n", tag, scanBusy ? "正在扫描..." : "未发现 AP");
    return;
  }

  float q = qualityFromRssi((int)lroundf(smoothRssi));
  Serial.printf("%s %-24s RSSI %4d dBm (平滑 %6.1f)  强度 %3d%%  %2d/%d 格\n",
                tag, activeSsid.c_str(), (int)lroundf(smoothRssi), smoothRssi,
                (int)(q * 100.0f), (int)lroundf(q * LED_COUNT), LED_COUNT);
}

// ---------------------------------------------------------------- 状态指示灯

static inline void writeStatusLed(int pin, bool on) {
  bool level = STATUS_LED_ACTIVE_LOW ? !on : on;
  digitalWrite(pin, level ? HIGH : LOW);
}

static void statusTick(uint32_t now) {
  bool busy = scanBusy ||
              (mode == MODE_STA && staSsid.length() && WiFi.status() != WL_CONNECTED);

  bool led1;
  if (busy) {
    led1 = (now / 120) % 2;     // 扫描 / 连接中：快闪
  } else if (rssiValid) {
    led1 = (now % 1000) < 60;   // 有读数：每秒心跳一下
  } else {
    led1 = (now % 2000) < 250;  // 没数据：慢闪
  }

  writeStatusLed(STATUS_LED1_PIN, led1);
  writeStatusLed(STATUS_LED2_PIN, bleConnected); // 蓝牙已连接常亮
}

// ---------------------------------------------------------------- 主流程

void setup() {
  Serial.begin(115200);
  delay(200);

  pinMode(BUTTON_PIN, BUTTON_ACTIVE_LOW ? INPUT_PULLUP : INPUT);

  pinMode(STATUS_LED1_PIN, OUTPUT);
  pinMode(STATUS_LED2_PIN, OUTPUT);
  writeStatusLed(STATUS_LED1_PIN, false);
  writeStatusLed(STATUS_LED2_PIN, false);

  strip.begin();
  strip.setBrightness(LED_BRIGHTNESS);
  strip.clear();
  strip.show();

  prefs.begin("rssi", false);
  staSsid = prefs.getString("ssid", STA_SSID);
  staPass = prefs.getString("pass", STA_PASS);
  ssidFilter = SSID_FILTER;

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.disconnect(false, false);

  bleBegin();

  // 开机自检：把环从 0 点满再熄灭
  for (int i = 0; i <= LED_COUNT; i++) {
    strip.clear();
    for (int p = 0; p < i; p++) {
      strip.setPixelColor(physIndex(p), qualityColor((float)p / (float)(LED_COUNT - 1)));
    }
    strip.show();
    delay(35);
  }
  delay(150);
  strip.clear();
  strip.show();

  printHelp();
  Serial.printf("模式: %s\n", mode == MODE_SCAN ? "扫描" : "连接");

  lastScanMs = millis() - SCAN_PERIOD_MS;
  scanAllowedAt = millis();
}

void loop() {
  uint32_t now = millis();

  handleSerial();
  pollButton(now);
  blePump(now);

  // 扫描进行中随时收结果；蓝牙客户端请求时，连接模式也会扫一次
  if (scanBusy) {
    pollScan();
  } else if (now >= scanAllowedAt) {
    bool due = (mode == MODE_SCAN) && (now - lastScanMs >= SCAN_PERIOD_MS);
    if (bleScanReq || due) startScan();
  }

  if (mode == MODE_STA && !scanBusy) {
    pollSta(now);
  }

  render(now);
  statusTick(now);
  report(now);
  delay(15);
}
