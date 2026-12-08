#pragma once

#include <Arduino.h>

// 串口控制台：命令解析 + 每秒状态上报
void consoleBegin();
void consoleTick(uint32_t now);
