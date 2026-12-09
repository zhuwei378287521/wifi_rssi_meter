#include "ring.h"

#include <Adafruit_NeoPixel.h>
#include <math.h>

#include "config.h"

// ============================================================================
// ring.cpp —— 灯环渲染的具体实现
// ============================================================================

// 灯带对象：24 颗、数据线 LED_PIN、GRB 颜色顺序、800kHz 时序。
// 注意 NeoPixel 的灯珠颜色是 GRB 顺序（不是 RGB），用 sStrip.Color() 时它内部会处理。
static Adafruit_NeoPixel sStrip(LED_COUNT, LED_PIN, NEO_GRB + NEO_KHZ800);

// 峰值指针状态：记录「历史最高信号」对应的灯珠位置，用来画那颗慢慢回落的灰色灯。
static float    sPeak      = 0.0f; // 峰值对应的灯数（浮点，例如 18.5 格）
static uint32_t sPeakHold  = 0;    // 峰值达到最高点的时刻（保持期起点）
static uint32_t sPeakDrop  = 0;    // 上一次峰值回落 1 格的时间（控制回落速度）

// ----------------------------------------------------------------------------
// 逻辑位置 -> 实际灯珠编号
// ----------------------------------------------------------------------------
// 逻辑上是「第 0 格在 12 点方向，顺时针编号」。但实际焊灯时可能起始角度不同、
// 绕线方向也可能反了，这里根据 config.h 的 RING_START_DEG / RING_CLOCKWISE
// 把逻辑序号换算成真实灯珠序号，这样改配置就能纠正方向，不用改渲染逻辑。
static int physIndex(int logical) {
  int idx = RING_CLOCKWISE ? logical : (LED_COUNT - logical) % LED_COUNT; // 方向
  idx = (idx + (RING_START_DEG * LED_COUNT) / 360) % LED_COUNT;           // 起始角度
  if (idx < 0) idx += LED_COUNT;
  return idx;
}

// ----------------------------------------------------------------------------
// 把一个 RGB 颜色按 0~255 的系数整体调暗（用于彗星尾巴、针尖呼吸等）
// ----------------------------------------------------------------------------
static uint32_t scaleColor(uint32_t c, uint8_t f) {
  uint8_t r = (c >> 16) & 0xFF;
  uint8_t g = (c >> 8)  & 0xFF;
  uint8_t b =  c        & 0xFF;
  return sStrip.Color((r * f) / 255, (g * f) / 255, (b * f) / 255);
}

// ----------------------------------------------------------------------------
// 在颜色 a 和 b 之间按比例 t（0~255）线性插值
// ----------------------------------------------------------------------------
static uint32_t blendColor(uint32_t a, uint32_t b, uint8_t t) {
  int ar = (a >> 16) & 0xFF, ag = (a >> 8) & 0xFF, ab = a & 0xFF;
  int br = (b >> 16) & 0xFF, bg = (b >> 8) & 0xFF, bb = b & 0xFF;
  return sStrip.Color(ar + (br - ar) * t / 255,
                      ag + (bg - ag) * t / 255,
                      ab + (bb - ab) * t / 255);
}

// ----------------------------------------------------------------------------
// 信号强度 -> 颜色：弱(红) -> 中(黄) -> 强(绿)
// ----------------------------------------------------------------------------
// 用 HSV 色相环：色相 0 = 红，走到约 120°（21845/65536）就是绿。
// q 从 0 到 1，色相从红一路扫过黄到绿。
static uint32_t qualityColor(float q) {
  q = constrain(q, 0.0f, 1.0f);
  return sStrip.ColorHSV((uint16_t)(q * 21845.0f), 255, 255);
}

// ----------------------------------------------------------------------------
// 信道占用程度 -> 颜色：AP 越多越拥挤、越红
// ----------------------------------------------------------------------------
// 一个信道上的 AP 数量决定这颗灯的颜色，直观反映"这个信道挤不挤"：
//   0 个 = 熄灭（空闲）
//   1 个 = 绿（通畅）
//   2 个 = 黄绿
//   3 个 = 黄
//   4 个 = 橙
//   5+ 个 = 红（拥挤，建议避开）
static uint32_t occupancyColor(uint8_t count) {
  if (count == 0) return sStrip.Color(0, 0, 0);       // 空闲：熄灭
  if (count == 1) return sStrip.Color(0, 255, 0);     // 绿：通畅
  if (count == 2) return sStrip.Color(130, 255, 0);   // 黄绿
  if (count == 3) return sStrip.Color(255, 230, 0);   // 黄
  if (count == 4) return sStrip.Color(255, 140, 0);   // 橙
  return sStrip.Color(255, 0, 0);                     // 5+ 红：拥挤
}

// ----------------------------------------------------------------------------
// 跑马灯（彗星）：一颗亮头 + 渐暗的尾巴，绕圈旋转，用于「连接中」动画
// ----------------------------------------------------------------------------
static void drawComet(uint32_t color, uint32_t now) {
  // 头部角度：每毫秒前进 0.3 度，约 1.2 秒转一圈
  const float head = fmodf((float)now * 0.30f, 360.0f);
  const float tail = 110.0f; // 尾巴长度（度），越短越干脆

  for (int p = 0; p < LED_COUNT; p++) {
    float ang = (float)p * (360.0f / LED_COUNT); // 这颗灯的角度
    float d = head - ang;                        // 离彗星头部的距离
    while (d < 0) d += 360.0f;                   // 归一化到 [0,360)
    if (d >= tail) continue;                     // 超出尾巴范围，熄灭
    float f = 1.0f - d / tail;                   // 越靠近头部越亮（1 -> 0）
    uint8_t v = (uint8_t)(255.0f * f * f);       // 平方衰减，尾巴更柔和
    sStrip.setPixelColor(physIndex(p), scaleColor(color, v));
  }
}

// ----------------------------------------------------------------------------
// 更新峰值指针：记录历史最高点，保持一会儿后按固定速度回落
// ----------------------------------------------------------------------------
static void updatePeak(float q, uint32_t now) {
  float lv = q * LED_COUNT; // 当前信号对应的灯数（浮点）

  if (lv >= sPeak - 0.01f) {
    // 信号达到了（或超过了）峰值：把峰值抬高，并重新开始保持计时
    sPeak = lv;
    sPeakHold = now;
  } else if (now - sPeakHold > PEAK_HOLD_MS) {
    // 信号低于峰值，且保持期已结束：开始以固定速度回落
    if (now - sPeakDrop >= PEAK_DECAY_MS) {
      sPeakDrop = now;
      sPeak -= 1.0f;        // 每 PEAK_DECAY_MS 回落 1 格
      if (sPeak < lv) sPeak = lv; // 回落到当前值以下就不再继续落
    }
  }
}

// ----------------------------------------------------------------------------
// 信号刻度：点亮 q * 24 颗灯，颜色按位置红→黄→绿渐变，末颗是白色针尖
// ----------------------------------------------------------------------------
static void drawMeter(float q, uint32_t now) {
  const float levelF = q * LED_COUNT;         // 应点亮的灯数（浮点）
  int level = (int)lroundf(levelF);           // 四舍五入成整数颗
  if (level > LED_COUNT) level = LED_COUNT;   // 封顶，防止越界

  // 已经点亮的部分：从第 0 颗开始依次点亮，颜色随位置从红渐变到绿。
  // 未点亮的灯保持熄灭（不做底环），这样「亮的越多 = 信号越强」一目了然。
  for (int p = 0; p < level; p++) {
    float f = (LED_COUNT > 1) ? (float)p / (float)(LED_COUNT - 1) : 1.0f;
    sStrip.setPixelColor(physIndex(p), qualityColor(f));
  }

  // 针尖：最后一颗亮的灯做成「偏白 + 轻微呼吸」，像表针的头部
  if (level > 0) {
    float breath = 0.78f + 0.22f * sinf((float)now / 260.0f); // 0.56~1.0 的呼吸
    uint32_t tip = blendColor(qualityColor(q), sStrip.Color(255, 255, 255), 150);
    sStrip.setPixelColor(physIndex(level - 1), scaleColor(tip, (uint8_t)(255.0f * breath)));
  }

  // 峰值指针：如果历史峰值比当前还高，在峰值位置点一颗灰色灯
  if (sPeak > levelF + 0.6f) {
    int pi = (int)lroundf(sPeak);
    if (pi >= LED_COUNT) pi = LED_COUNT - 1;
    sStrip.setPixelColor(physIndex(pi), sStrip.Color(90, 90, 90));
  }
}

// 刻度 = 更新峰值 + 画刻度
static void drawGauge(float q, uint32_t now) {
  updatePeak(q, now);
  drawMeter(q, now);
}

// ----------------------------------------------------------------------------
// 初始化灯带
// ----------------------------------------------------------------------------
void ringBegin() {
  sStrip.begin();
  sStrip.setBrightness(BRIGHTNESS_LEVELS[BRIGHTNESS_DEFAULT_INDEX]); // 上电默认亮度
  sStrip.clear();
  sStrip.show();
}

// ----------------------------------------------------------------------------
// 运行时改亮度：把新值写进灯带并立即刷新，这样正在显示的画面马上变暗/变亮
// ----------------------------------------------------------------------------
void ringSetBrightness(uint8_t b) {
  sStrip.setBrightness(b); // 灯带的全局亮度上限（每颗灯的实际亮度都乘这个）
  sStrip.show();           // 立即生效，不用等下一帧
}

// ----------------------------------------------------------------------------
// 开机自检动画：跑一圈确认 24 颗灯都能亮、顺序正确、颜色正常
// ----------------------------------------------------------------------------
void ringBootAnimation() {
  // 1) 逐颗白灯跑马：一颗一颗依次点亮，检查每颗灯珠都工作、顺序没乱
  for (int i = 0; i < LED_COUNT; i++) {
    sStrip.clear();
    sStrip.setPixelColor(physIndex(i), sStrip.Color(255, 255, 255));
    sStrip.show();
    delay(40);
  }

  // 2) 全白闪一下：检查白色显示和整体亮度
  for (int p = 0; p < LED_COUNT; p++) {
    sStrip.setPixelColor(physIndex(p), sStrip.Color(255, 255, 255));
  }
  sStrip.show();
  delay(160);

  // 3) 红→绿渐变累积点亮：检查 RGB 色彩和满圈效果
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

// ----------------------------------------------------------------------------
// 每帧渲染：根据状态选一种画面
// ----------------------------------------------------------------------------
void ringRender(uint32_t now, const MeterView &view) {
  sStrip.clear(); // 先全灭，再按状态重新画（这样上一帧的灯不会残留）

  if (view.busy) {
    // 连接中：蓝色彗星跑马
    sPeak = 0.0f; // 清掉旧峰值，避免连接新网络时残留旧网络的峰值
    drawComet(sStrip.Color(0, 60, 255), now);
  } else if (view.valid) {
    // 已连接：画信号刻度
    drawGauge(meterQuality((int)view.rssi), now);
  } else {
    // 未配置 / 待机：整圈蓝色缓慢呼吸，提示设备在等配置
    float v = 0.5f + 0.5f * sinf((float)now / 1500.0f); // 0~1 正弦
    uint8_t b = (uint8_t)(40.0f + v * 140.0f);          // 亮度在 40~180 之间呼吸
    for (int p = 0; p < LED_COUNT; p++) {
      sStrip.setPixelColor(physIndex(p), sStrip.Color(0, 0, b));
    }
  }

  sStrip.show(); // 把所有 setPixelColor 的结果一次性推送到灯带
}

// ----------------------------------------------------------------------------
// 信道占用渲染：第 N 颗灯 = 第 N 信道（信道 1 在 12 点方向，顺时针排到信道 13）
// ----------------------------------------------------------------------------
void ringRenderChannels(const uint8_t *counts, uint8_t numChannels) {
  sStrip.clear();
  // 只点亮前 numChannels 颗（13 颗对应信道 1~13），其余 11 颗保持熄灭
  for (int ch = 0; ch < numChannels && ch < LED_COUNT; ch++) {
    sStrip.setPixelColor(physIndex(ch), occupancyColor(counts[ch]));
  }
  sStrip.show();
}
