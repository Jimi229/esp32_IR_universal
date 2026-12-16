#pragma once

#include <Arduino.h>

// 从 NVS 载入已保存的 WiFi 凭据并开始连接（非阻塞）
void wifiMgrBegin();

// 需在主循环中持续调用
void wifiMgrPoll();

// STA 是否已连上
bool wifiMgrConnected();

// 配网热点是否开启
bool wifiMgrPortalActive();
const char* wifiMgrPortalSSID();

// 凭据管理（NVS，命名空间 wifi）
int wifiMgrCredCount();
const char* wifiMgrCredSSID(int i);
bool wifiMgrCredAdd(const char* ssid, const char* password);
bool wifiMgrCredRemove(const char* ssid);

// 立即按当前顺序重新尝试连接
void wifiMgrRequestReconnect();
