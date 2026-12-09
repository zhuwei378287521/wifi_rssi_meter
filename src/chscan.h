#pragma once

#include <Arduino.h>

// ============================================================================
// chscan.h —— WiFi 信道占用扫描模块
// ----------------------------------------------------------------------------
// 职责：定期扫描周围 WiFi，统计每个信道（1~13）上各有多少个 AP（占用程度），
// 供灯环显示。与 meter（连接测信号）互斥——信道模式下 meter 暂停。
//
// 显示映射：第 N 颗灯 = 第 N 信道；颜色表示该信道上的 AP 数量（见 ring.cpp）。
// 例如：信道 6 上挤了 5 个 AP，那第 6 颗灯就是红色；信道 1 空着，第 1 颗灯熄灭。
//
// 扫描用异步方式（不阻塞主循环），所以扫描期间按键依然能响应。
// ============================================================================

// 初始化：清空计数，让下一次 tick 立即开始扫描。切换进信道模式时调用。
void chscanBegin();

// 每帧调用：到时间就启动一次异步扫描，扫完统计各信道 AP 数。
void chscanTick(uint32_t now);

// 查询某信道（1~13）上的 AP 数量；越界返回 0。
uint8_t chscanCount(uint8_t channel);

// 返回支持的信道数（13）。
uint8_t chscanChannelCount();

// 最近一次扫描的 AP 详情，供串口 "channel N" 命令列出某信道的 AP 名字。
uint8_t chscanApCount();           // 最近一次扫描到的 AP 总数
String  chscanApSsid(uint8_t i);   // 第 i 个 AP 的名字
int16_t chscanApRssi(uint8_t i);   // 第 i 个 AP 的强度
uint8_t chscanApChannel(uint8_t i);// 第 i 个 AP 所在信道
