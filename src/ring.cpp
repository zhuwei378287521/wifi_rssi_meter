#include "ring.h"

#include <Adafruit_NeoPixel.h>
#include <math.h>

#include "config.h"

static Adafruit_NeoPixel sStrip(LED_COUNT, LED_PIN, NEO_GRB + NEO_KHZ800);

static float sPeak = 0.0f;
static uint32_t sPeakHold = 0;
static uint32_t sPeakDrop = 0;
static MeterMode sLastMode = MODE_SCAN;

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
  return sStrip.Color((r * f) / 255, (g * f) / 255, (b * f) / 255);
}

static uint32_t blendColor(uint32_t a, uint32_t b, uint8_t t) {
  int ar = (a >> 16) & 0xFF, ag = (a >> 8) & 0xFF, ab = a & 0xFF;
  int br = (b >> 16) & 0xFF, bg = (b >> 8) & 0xFF, bb = b & 0xFF;
  return sStrip.Color(ar + (br - ar) * t / 255,
                      ag + (bg - ag) * t / 255,
                      ab + (bb - ab) * t / 255);
}

// 红(弱) -> 黄 -> 绿(强)
static uint32_t qualityColor(float q) {
  q = constrain(q, 0.0f, 1.0f);
  return sStrip.ColorHSV((uint16_t)(q * 21845.0f), 255, 255);
}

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
    sStrip.setPixelColor(physIndex(p), scaleColor(color, v));
  }
}

static void drawNoSignal(uint32_t now) {
  float pulse = 0.35f + 0.65f * (0.5f + 0.5f * sinf((float)now / 420.0f));
  uint8_t v = (uint8_t)(90.0f * pulse);
  for (int p = 0; p < LED_COUNT; p++) {
    sStrip.setPixelColor(physIndex(p), sStrip.Color(v, 0, 0));
  }
}

static void updatePeak(float q, uint32_t now) {
  float lv = q * LED_COUNT;
  if (lv >= sPeak - 0.01f) {
    sPeak = lv;
    sPeakHold = now;
  } else if (now - sPeakHold > PEAK_HOLD_MS) {
    if (now - sPeakDrop >= PEAK_DECAY_MS) {
      sPeakDrop = now;
      sPeak -= 1.0f;
      if (sPeak < lv) sPeak = lv;
    }
  }
}

static void drawMeter(float q, uint32_t now) {
  const float levelF = q * LED_COUNT;
  int level = (int)lroundf(levelF);
  if (level > LED_COUNT) level = LED_COUNT;

  // 暗底环，让刻度在暗处也能看见
  for (int p = 0; p < LED_COUNT; p++) {
    sStrip.setPixelColor(physIndex(p), sStrip.Color(0, 0, 70));
  }

  // 已经点亮的部分：从头到尾 红->黄->绿
  for (int p = 0; p < level; p++) {
    float f = (LED_COUNT > 1) ? (float)p / (float)(LED_COUNT - 1) : 1.0f;
    sStrip.setPixelColor(physIndex(p), qualityColor(f));
  }

  // 针尖：偏白 + 呼吸
  if (level > 0) {
    float breath = 0.78f + 0.22f * sinf((float)now / 260.0f);
    uint32_t tip = blendColor(qualityColor(q), sStrip.Color(255, 255, 255), 150);
    sStrip.setPixelColor(physIndex(level - 1), scaleColor(tip, (uint8_t)(255.0f * breath)));
  }

  // 峰值指针
  if (sPeak > levelF + 0.6f) {
    int pi = (int)lroundf(sPeak);
    if (pi >= LED_COUNT) pi = LED_COUNT - 1;
    sStrip.setPixelColor(physIndex(pi), sStrip.Color(90, 90, 90));
  }
}

static void drawGauge(float q, uint32_t now) {
  updatePeak(q, now);
  drawMeter(q, now);
}

void ringBegin() {
  sStrip.begin();
  sStrip.setBrightness(LED_BRIGHTNESS);
  sStrip.clear();
  sStrip.show();
}

void ringBootAnimation() {
  // 1) 逐颗白灯跑马：检查每颗灯珠都亮、位置顺序正确
  for (int i = 0; i < LED_COUNT; i++) {
    sStrip.clear();
    sStrip.setPixelColor(physIndex(i), sStrip.Color(255, 255, 255));
    sStrip.show();
    delay(40);
  }

  // 2) 全白闪一下：检查白色显示与亮度
  for (int p = 0; p < LED_COUNT; p++) {
    sStrip.setPixelColor(physIndex(p), sStrip.Color(255, 255, 255));
  }
  sStrip.show();
  delay(160);

  // 3) 红→绿渐变累积点亮：检查 RGB 色彩与满圈
  for (int i = 0; i <= LED_COUNT; i++) {
    sStrip.clear();
    for (int p = 0; p < i; p++) {
      sStrip.setPixelColor(physIndex(p), qualityColor((float)p / (float)(LED_COUNT - 1)));
    }
    sStrip.show();
    delay(25);
  }

  delay(200);
  sStrip.clear();
  sStrip.show();
}

void ringRender(uint32_t now, const MeterView &view) {
  if (view.mode != sLastMode) { // 切模式时清掉峰值，避免残留
    sLastMode = view.mode;
    sPeak = 0.0f;
  }

  sStrip.clear();

  if (view.mode == MODE_SCAN) {
    if (view.scanning && !view.valid) {
      drawComet(sStrip.Color(0, 60, 255), now); // 首次扫描
    } else if (!view.valid) {
      drawNoSignal(now);
    } else {
      drawGauge(meterQuality((int)lroundf(view.rssi)), now);
    }
  } else {
    if (view.noCreds) {
      drawNoSignal(now);
    } else if (view.connecting) {
      drawComet(sStrip.Color(255, 120, 0), now); // 连接中
    } else if (!view.valid) {
      drawNoSignal(now);
    } else {
      drawGauge(meterQuality((int)lroundf(view.rssi)), now);
    }
  }

  sStrip.show();
}
