#include "ble_service.h"

#include <NimBLEDevice.h>
#include <math.h>

#include "config.h"
#include "meter.h"

// 自定义 GATT 服务
static const char *BLE_NAME     = "WIFI-Meter";
static const char *UUID_SERVICE = "0000ffe0-0000-1000-8000-00805f9b34fb";
static const char *UUID_CMD     = "0000ffe1-0000-1000-8000-00805f9b34fb";
static const char *UUID_DATA    = "0000ffe2-0000-1000-8000-00805f9b34fb";

static NimBLEServer *sServer = nullptr;
static NimBLECharacteristic *sData = nullptr;

static volatile bool sConnected = false;
static volatile bool sScanRequested = false;
static bool sMonitor = false;

// BLE 回调跑在蓝牙任务里，命令只做搬运，真正执行交给主循环
static char sPending[96];
static volatile bool sPendingFlag = false;
static portMUX_TYPE sMux = portMUX_INITIALIZER_UNLOCKED;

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
  uint8_t n = meterApCount();
  if (n > 16) n = 16;

  int idx[16];
  for (uint8_t i = 0; i < n; i++) idx[i] = i;
  for (uint8_t i = 1; i < n; i++) { // 按 RSSI 从强到弱插入排序
    int v = idx[i];
    int j = (int)i - 1;
    while (j >= 0 && meterApRssi((uint8_t)idx[j]) < meterApRssi((uint8_t)v)) {
      idx[j + 1] = idx[j];
      j--;
    }
    idx[j + 1] = v;
  }

  String s = "{\"t\":\"scan\",\"n\":[";
  for (uint8_t i = 0; i < n; i++) {
    uint8_t k = (uint8_t)idx[i];
    if (i) s += ',';
    s += "[\"" + jsonEscape(meterApSsid(k)) + "\"," + String(meterApRssi(k)) + "," +
         String(meterApChannel(k)) + "]";
  }
  s += "]}";
  return s;
}

static String buildInfoJson() {
  MeterView v = meterView();
  float q = v.valid ? meterQuality((int)lroundf(v.rssi)) : 0.0f;

  String s = "{\"t\":\"info\",\"m\":\"";
  s += (v.mode == MODE_SCAN) ? "scan" : "sta";
  s += "\",\"ok\":";
  s += v.valid ? "1" : "0";
  s += ",\"conn\":";
  s += (v.mode == MODE_STA && meterStaConnected()) ? "1" : "0";
  s += ",\"ssid\":\"" + jsonEscape(meterActiveSsid()) + "\"";
  s += ",\"rssi\":" + String((int)lroundf(v.rssi));
  s += ",\"q\":" + String((int)(q * 100.0f + 0.5f));
  s += ",\"lvl\":" + String((int)lroundf(q * LED_COUNT));
  s += "}";
  return s;
}

// 每条 JSON 以 \n 结尾；按 20 字节切片通知，客户端负责拼包
static void bleSend(const String &payload) {
  if (!sConnected || sData == nullptr) return;
  String s = payload;
  s += '\n';

  const size_t CHUNK = 20;
  for (size_t i = 0; i < s.length(); i += CHUNK) {
    size_t n = s.length() - i;
    if (n > CHUNK) n = CHUNK;
    sData->notify((const uint8_t *)s.c_str() + i, n);
    delay(8); // 给协议栈留出排队时间，否则连续通知会被丢
  }
}

static void onScanDone(bool ok) {
  if (!sScanRequested) return;
  sScanRequested = false;
  if (ok) {
    bleSend(buildScanJson());
  } else {
    bleSend("{\"t\":\"err\",\"msg\":\"scan failed\"}");
  }
}

static void handleLine(String line) {
  line.trim();
  if (!line.length()) return;

  int sp = line.indexOf(' ');
  String cmd = (sp < 0) ? line : line.substring(0, sp);
  String arg = (sp < 0) ? "" : line.substring(sp + 1);
  arg.trim();
  cmd.toLowerCase();

  if (cmd == "scan") {
    sScanRequested = true;
    meterRequestScan();
  } else if (cmd == "info") {
    bleSend(buildInfoJson());
  } else if (cmd == "monitor") {
    sMonitor = (arg.equalsIgnoreCase("on") || arg == "1");
    bleSend(sMonitor ? "{\"t\":\"ack\",\"msg\":\"monitor on\"}"
                     : "{\"t\":\"ack\",\"msg\":\"monitor off\"}");
  } else if (cmd == "filter") {
    meterSetFilter(arg);
    bleSend("{\"t\":\"ack\",\"msg\":\"filter\"}");
  } else if (cmd == "mode") {
    if (arg.startsWith("scan") || arg == "0") {
      meterSetMode(MODE_SCAN);
    } else if (arg.startsWith("sta") || arg == "1") {
      meterSetMode(MODE_STA);
    }
    bleSend("{\"t\":\"ack\",\"msg\":\"mode\"}");
  } else {
    bleSend("{\"t\":\"err\",\"msg\":\"unknown\"}");
  }
}

class ServerCallbacks : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer *s, NimBLEConnInfo &info) override {
    sConnected = true;
    Serial.println("[BLE] 客户端已连接");
  }

  void onDisconnect(NimBLEServer *s, NimBLEConnInfo &info, int reason) override {
    sConnected = false;
    sMonitor = false;
    sScanRequested = false;
    Serial.println("[BLE] 客户端断开，继续广播");
    NimBLEDevice::startAdvertising();
  }
};

class CmdCallbacks : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic *c, NimBLEConnInfo &info) override {
    NimBLEAttValue v = c->getValue();
    size_t n = v.length();
    if (n == 0) return;

    portENTER_CRITICAL(&sMux);
    if (n > sizeof(sPending) - 1) n = sizeof(sPending) - 1;
    memcpy(sPending, v.data(), n);
    sPending[n] = 0;
    sPendingFlag = true;
    portEXIT_CRITICAL(&sMux);
  }
};

void bleBegin() {
  NimBLEDevice::init(BLE_NAME);
  NimBLEDevice::setMTU(185);

  sServer = NimBLEDevice::createServer();
  sServer->setCallbacks(new ServerCallbacks());

  NimBLEService *svc = sServer->createService(UUID_SERVICE);
  NimBLECharacteristic *cmd = svc->createCharacteristic(
      UUID_CMD, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR);
  cmd->setCallbacks(new CmdCallbacks());
  sData = svc->createCharacteristic(UUID_DATA, NIMBLE_PROPERTY::NOTIFY);
  svc->start();

  NimBLEAdvertising *adv = NimBLEDevice::getAdvertising();
  adv->addServiceUUID(svc->getUUID()); // 广播里必须带服务 UUID，否则浏览器搜不到
  adv->start();

  meterOnScanDone(onScanDone);
  Serial.printf("[BLE] 广播中，设备名 %s\n", BLE_NAME);
}

void bleTick(uint32_t now) {
  static uint32_t lastInfo = 0;

  char tmp[sizeof(sPending)];
  bool have = false;
  portENTER_CRITICAL(&sMux);
  if (sPendingFlag) {
    memcpy(tmp, sPending, sizeof(tmp));
    sPendingFlag = false;
    have = true;
  }
  portEXIT_CRITICAL(&sMux);
  if (have) handleLine(String(tmp));

  if (sMonitor && sConnected && now - lastInfo >= 1000) {
    lastInfo = now;
    bleSend(buildInfoJson());
  }
}

bool bleIsConnected() {
  return sConnected;
}
