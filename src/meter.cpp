#include "meter.h"

#include <WiFi.h>
#include <Preferences.h> // ESP32 的 NVS 键值存储，保存 WiFi 凭据用
#include <math.h>        // lroundf / constrain 等

#include "config.h"

// ============================================================================
// meter.cpp —— 连接 + RSSI 测量的具体实现
// ============================================================================

// --- 模块内部状态（全部 static，外部只能通过 meterView() 读） ---
static Preferences sPrefs;            // NVS 句柄，读写 WiFi 凭据
static String      sSsid;             // 目标路由器名
static String      sPass;             // 目标路由器密码

static bool        sValid     = false; // 是否有有效读数（已连接且读过 RSSI）
static String      sActiveSsid;       // 当前实际连上的 AP 名
static int16_t     sRssi      = -127;  // 平滑后的 RSSI 输出（-127 表示无值）
static float       sSmooth    = (float)RSSI_MIN; // EMA 平滑器的内部累积值

static bool        sPaused      = false; // 是否暂停（信道扫描模式下 true）
static bool        sWasConnected = false; // 上一帧的连接状态，做边沿检测用

static uint32_t    sLastConnectTry = 0; // 上次尝试重连的时间，用于限频
static uint32_t    sLastRssi       = 0; // 上次读 RSSI 的时间，用于 200ms 限频

// ----------------------------------------------------------------------------
// RSSI -> 0..1 强度比例
// ----------------------------------------------------------------------------
// 线性映射并夹到 [0,1]：越接近 RSSI_MAX 越接近 1（满格），越接近 RSSI_MIN 越接近 0。
float meterQuality(int rssi) {
  if (rssi >= RSSI_MAX) return 1.0f;                 // 信号强到封顶
  if (rssi <= RSSI_MIN) return 0.0f;                 // 信号弱到地板
  return (float)(rssi - RSSI_MIN) / (float)(RSSI_MAX - RSSI_MIN); // 中间线性
}

// ----------------------------------------------------------------------------
// 从 NVS 加载保存的凭据；没有则回退到 config.h 里的 STA_SSID / STA_PASS
// ----------------------------------------------------------------------------
static void loadCredentials() {
  sPrefs.begin("wifi", true);                 // true = 只读模式打开命名空间
  sSsid = sPrefs.getString("ssid", STA_SSID); // 键 "ssid"，缺省用配置里的默认值
  sPass = sPrefs.getString("pass", STA_PASS); // 键 "pass"
  sPrefs.end();                               // 关闭，释放 NVS 句柄
}

// ----------------------------------------------------------------------------
// 初始化：进入 STA 模式并开始连接
// ----------------------------------------------------------------------------
void meterBegin() {
  loadCredentials();
  WiFi.mode(WIFI_STA);     // 只做客户端（STA），不做热点（AP）
  WiFi.disconnect();       // 先清掉任何残留连接状态

  if (sSsid.length()) {
    // 已经配置过目标，直接发起连接
    Serial.printf("[WiFi] 连接 %s ...\n", sSsid.c_str());
    WiFi.begin(sSsid.c_str(), sPass.c_str());
  } else {
    // 还没配置，提示用户用串口命令设置
    Serial.println("[WiFi] 未配置，用命令 wifi <ssid> <密码> 设置目标路由器");
  }
}

// ----------------------------------------------------------------------------
// 设置目标路由器（串口 "wifi <ssid> <密码>" 命令调用）
// ----------------------------------------------------------------------------
void meterSetWifi(const String &ssid, const String &pass) {
  // 1) 更新内存中的凭据
  sSsid = ssid;
  sPass = pass;

  // 2) 写入 NVS，掉电不丢（false = 读写模式）
  sPrefs.begin("wifi", false);
  sPrefs.putString("ssid", ssid);
  sPrefs.putString("pass", pass);
  sPrefs.end();

  // 3) 清空旧读数，避免把上一个网络的 RSSI 显示成新网络的
  sValid = false;
  sSmooth = (float)RSSI_MIN;
  sRssi = -127;
  sActiveSsid = "";

  // 4) 断开并重新连接新目标
  WiFi.disconnect();
  WiFi.begin(ssid.c_str(), pass.c_str());
  Serial.printf("[WiFi] 重新连接 %s ...\n", ssid.c_str());
}

// ----------------------------------------------------------------------------
// 暂停连接（切到「信道扫描」模式时用）：断开 WiFi、清空读数、停止重连
// ----------------------------------------------------------------------------
void meterPause() {
  sPaused = true;
  sWasConnected = false; // 重置边沿检测，避免恢复时误打印"断开"
  WiFi.disconnect();     // 断开，让射频空出来给信道扫描用
  sValid = false;        // 清空读数
  sRssi = -127;
  sActiveSsid = "";
}

// ----------------------------------------------------------------------------
// 恢复连接（切回「信号强度」模式时用）：重新连接目标路由器
// ----------------------------------------------------------------------------
void meterResume() {
  sPaused = false;
  sWasConnected = false;  // 重置边沿检测
  sLastConnectTry = 0;    // 让 tick 立即发起一次连接尝试
  if (sSsid.length()) {
    WiFi.disconnect();
    WiFi.begin(sSsid.c_str(), sPass.c_str());
    Serial.printf("[WiFi] 恢复连接 %s ...\n", sSsid.c_str());
  }
}

// ----------------------------------------------------------------------------
// 每帧主逻辑：状态机（连接中 / 已连接读 RSSI / 断开重连）
// ----------------------------------------------------------------------------
void meterTick(uint32_t now) {
  if (sPaused) return; // 暂停时不做任何连接/RSSI 操作（信道扫描模式下）

  bool connected = (WiFi.status() == WL_CONNECTED);

  if (connected) {
    // --- 已连接 ---
    if (!sWasConnected) {
      // 刚连上（上升沿）：记录 AP 名并打印一次
      sActiveSsid = WiFi.SSID();
      Serial.printf("[WiFi] 已连接 %s\n", sActiveSsid.c_str());
    }

    // 每 200ms 读一次 RSSI（WiFi.RSSI() 很轻量，但没必要每帧都读）
    if (now - sLastRssi >= 200) {
      sLastRssi = now;
      int r = (int)WiFi.RSSI(); // 当前连接强度，负数 dBm

      // EMA 指数移动平均平滑：
      //   第一次读数直接作为初值，之后每次向新值靠近 alpha 的比例。
      //   这样灯环不会因为无线信号的自然抖动而疯狂闪烁。
      if (!sValid) {
        sSmooth = (float)r; // 首次：直接取当前值，避免从 RSSI_MIN 慢慢爬升
      } else {
        sSmooth += SMOOTH_ALPHA * ((float)r - sSmooth);
      }
      sSmooth = constrain(sSmooth, (float)RSSI_MIN, (float)RSSI_MAX); // 夹到合法区间
      sRssi = (int16_t)lroundf(sSmooth); // 四舍五入成整数 dBm 输出
      sValid = true;
      sActiveSsid = WiFi.SSID(); // 每次都刷新，防止中途换了 AP
    }
  } else {
    // --- 未连接 ---
    if (sWasConnected) {
      // 刚断开（下降沿）：打印并清空读数
      Serial.println("[WiFi] 连接断开");
      sValid = false;
      sRssi = -127;
    }

    // 已配置目标且距离上次重连尝试超过 5 秒，就再试一次（限频，避免死循环狂连）
    if (sSsid.length() && now - sLastConnectTry >= 5000) {
      sLastConnectTry = now;
      WiFi.disconnect();
      WiFi.begin(sSsid.c_str(), sPass.c_str());
      Serial.printf("[WiFi] 重连 %s ...\n", sSsid.c_str());
    }
  }

  sWasConnected = connected; // 记住本帧状态，供下一帧做边沿检测
}

// ----------------------------------------------------------------------------
// 取状态快照
// ----------------------------------------------------------------------------
MeterView meterView() {
  MeterView v;
  // busy = 已配置目标但还没连上（给灯环「连接中」动画用）；暂停时不显示"连接中"
  v.busy  = !sPaused && (WiFi.status() != WL_CONNECTED) && (sSsid.length() > 0);
  v.valid = sValid;      // 是否已连接且有读数
  v.rssi  = sRssi;       // 平滑后的强度
  v.ssid  = sActiveSsid; // AP 名
  return v;
}
