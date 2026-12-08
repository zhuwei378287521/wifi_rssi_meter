#pragma once

#include <Arduino.h>

// 蓝牙 GATT 服务：ffe1 收命令，ffe2 推 JSON
void bleBegin();
void bleTick(uint32_t now);
bool bleIsConnected();
