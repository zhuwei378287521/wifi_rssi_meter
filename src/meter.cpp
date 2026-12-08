#include "meter.h"

#include <WiFi.h>
#include <Preferences.h>
#include <math.h>

#include "config.h"

static MeterMode sMode = MODE_SCAN;

static String sStaSsid;
static String sStaPass;
static String sFilter;
static String sActiveSsid;

static float sSmooth = RSSI_MIN;
static bool sValid = false;
static uint32_t sRssiTime = 0;
static uint32_t sStaBegin = 0;

static bool sScanBusy = false;
static bool sForceScan = false;
static uint32_t sLastScan = 0;
static uint32_t sScanAllowedAt = 0;

static const uint8_t MAX_AP = 16;
struct ApEntry {
  String ssid;
  int16_t rssi;
  uint8_t ch;
};
static ApEntry sAps[MAX_AP];
static uint8_t sApCount = 0;

static void (*sScanDoneHandler)(bool ok) = nullptr;
static Preferences sPrefs;

float meterQuality(int rssi) {
  if (rssi >= RSSI_MAX) return 1.0f;
  if (rssi <= RSSI_MIN) return 0.0f;
  return (float)(rssi - RSSI_MIN) / (float)(RSSI_MAX - RSSI_MIN);
}

static void notifyScanDone(bool ok) {
  if (sScanDoneHandler) sScanDoneHandler(ok);
}

static void pushRssi(int rssi, const String &name) {
  if (!sValid) {
    sSmooth = (float)rssi;
  } else {
    sSmooth += SMOOTH_ALPHA * ((float)rssi - sSmooth);
  }
  sSmooth = constrain(sSmooth, (float)RSSI_MIN, (float)RSSI_MAX);
  sValid = true;
  sRssiTime = millis();
  sActiveSsid = name;
}

static void processScan(int n) {
  int best = -127;
  String bestName = "";
  sApCount = 0;

  for (int i = 0; i < n; i++) {
    String name = WiFi.SSID(i);
    if (name.length() == 0) continue;
    int rssi = WiFi.RSSI(i);

    // 完整结果留给蓝牙客户端，不受 SSID 过滤影响
    if (sApCount < MAX_AP) {
      sAps[sApCount].ssid = name;
      sAps[sApCount].rssi = (int16_t)rssi;
      sAps[sApCount].ch = (uint8_t)WiFi.channel(i);
      sApCount++;
    }

    if (sFilter.length() && name.indexOf(sFilter) < 0) continue;
    if (rssi > best) {
      best = rssi;
      bestName = name;
    }
  }

  // 连接模式下的扫描只为蓝牙列表服务，不能顶掉当前路由器的读数
  if (best == -127) {
    if (sMode == MODE_SCAN) {
      sValid = false;
      sActiveSsid = "";
    }
    return;
  }
  if (sMode == MODE_SCAN) pushRssi(best, bestName);
}

static void startScan() {
  if (sScanBusy) return;
  sForceScan = false;
  WiFi.scanDelete();
  int16_t r = WiFi.scanNetworks(true, false); // 异步，不阻塞动画
  sLastScan = millis();
  if (r == WIFI_SCAN_FAILED) {
    sScanBusy = false;
    notifyScanDone(false);
    return;
  }
  sScanBusy = true;
}

static void pollScan() {
  if (!sScanBusy) return;
  int16_t n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING) return;
  sScanBusy = false;

  if (n == WIFI_SCAN_FAILED) {
    if (sMode == MODE_SCAN) sValid = false;
    notifyScanDone(false);
    return;
  }

  processScan(n);
  WiFi.scanDelete();
  notifyScanDone(true);
}

static void pollSta(uint32_t now) {
  if (sStaSsid.length() == 0) return;

  if (WiFi.status() == WL_CONNECTED) {
    int rssi = WiFi.RSSI();
    if (rssi < 0) pushRssi(rssi, WiFi.SSID());
    sStaBegin = now;
  } else {
    if (sValid && now - sRssiTime > 5000) sValid = false;
    if (now - sStaBegin > 15000) {
      Serial.printf("[连接] 重连 %s ...\n", sStaSsid.c_str());
      WiFi.disconnect();
      WiFi.begin(sStaSsid.c_str(), sStaPass.c_str());
      sStaBegin = now;
    }
  }
}

void meterBegin() {
  sPrefs.begin("rssi", false);
  sStaSsid = sPrefs.getString("ssid", STA_SSID);
  sStaPass = sPrefs.getString("pass", STA_PASS);
  sFilter = SSID_FILTER;

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.disconnect(false, false);

  sLastScan = millis() - SCAN_PERIOD_MS;
  sScanAllowedAt = millis();
}

void meterTick(uint32_t now) {
  if (sScanBusy) {
    pollScan();
  } else if (now >= sScanAllowedAt) {
    bool due = (sMode == MODE_SCAN) && (now - sLastScan >= SCAN_PERIOD_MS);
    if (sForceScan || due) startScan();
  }

  if (sMode == MODE_STA && !sScanBusy) pollSta(now);
}

MeterView meterView() {
  MeterView v;
  v.mode = sMode;
  v.scanning = sScanBusy;
  v.connecting = (sMode == MODE_STA) && sStaSsid.length() && (WiFi.status() != WL_CONNECTED);
  v.noCreds = (sMode == MODE_STA) && (sStaSsid.length() == 0);
  v.valid = sValid;
  v.rssi = sSmooth;
  return v;
}

void meterSetMode(MeterMode m) {
  sMode = m;
  sValid = false;
  sActiveSsid = "";
  sSmooth = RSSI_MIN;

  if (m == MODE_SCAN) {
    WiFi.disconnect(false, false);
    WiFi.scanDelete();
    sScanBusy = false;
    sScanAllowedAt = millis() + 400;
    sLastScan = millis() - SCAN_PERIOD_MS;
  } else {
    WiFi.scanDelete();
    sScanBusy = false;
    if (sStaSsid.length()) {
      WiFi.begin(sStaSsid.c_str(), sStaPass.c_str());
      sStaBegin = millis();
    }
  }
}

void meterRescan() {
  if (sMode == MODE_SCAN) {
    sForceScan = true;
    sValid = false;
  } else {
    WiFi.disconnect();
    if (sStaSsid.length()) WiFi.begin(sStaSsid.c_str(), sStaPass.c_str());
    sStaBegin = millis();
    sValid = false;
  }
}

void meterRequestScan() {
  sForceScan = true;
}

void meterSetFilter(const String &f) {
  sFilter = f;
  sValid = false;
}

void meterSetCredentials(const String &ssid, const String &pass) {
  sStaSsid = ssid;
  sStaPass = pass;
  sPrefs.putString("ssid", ssid);
  sPrefs.putString("pass", pass);
  meterSetMode(MODE_STA);
}

void meterOnScanDone(void (*handler)(bool ok)) {
  sScanDoneHandler = handler;
}

const String &meterSsid() {
  return sStaSsid;
}

String meterActiveSsid() {
  return sActiveSsid;
}

bool meterStaConnected() {
  return WiFi.status() == WL_CONNECTED;
}

uint8_t meterApCount() {
  return sApCount;
}

String meterApSsid(uint8_t i) {
  return (i < sApCount) ? sAps[i].ssid : String();
}

int meterApRssi(uint8_t i) {
  return (i < sApCount) ? sAps[i].rssi : -127;
}

uint8_t meterApChannel(uint8_t i) {
  return (i < sApCount) ? sAps[i].ch : 0;
}
