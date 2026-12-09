#pragma once

#include <Arduino.h>

#include "meter.h"

// ============================================================================
// ring.h —— 24 颗 WS2812 灯环的渲染模块
// ----------------------------------------------------------------------------
// 职责：把 MeterView（连接状态 + 信号强度）翻译成 24 颗灯珠的颜色，并驱动灯带。
// 不关心 WiFi 是怎么连上的，只负责「画」。
//
// 三种显示状态（由 MeterView 决定）：
//   busy  = 连接中    → 蓝色跑马灯（彗星扫过一圈，提示正在工作）
//   valid = 已连接    → 信号刻度（红→黄→绿，点亮颗数 = 信号强度）
//   其余  = 未配置    → 整圈蓝色呼吸（提示等待配置）
// ============================================================================

// 初始化灯带（设置亮度、清空）。setup() 里调用一次。
void ringBegin();

// 运行时改变全局亮度（0~255），立即生效。亮度调节键短按时调用。
void ringSetBrightness(uint8_t b);

// 开机自检动画：逐颗白灯跑马 → 全白闪 → 红到绿渐变累积，用来肉眼确认
// 24 颗灯都亮、顺序和颜色都正常。
void ringBootAnimation();

// 每帧渲染一帧画面。now 是当前 millis()，view 是 meter 产出的状态快照。
void ringRender(uint32_t now, const MeterView &view);

// 信道占用渲染：第 N 颗灯 = 第 N 信道，颜色表示该信道上的 AP 数量（占用程度）。
// counts 是每个信道的 AP 数（下标 0 = 信道 1），numChannels 是信道总数（13）。
void ringRenderChannels(const uint8_t *counts, uint8_t numChannels);
