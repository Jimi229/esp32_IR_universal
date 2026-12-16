#pragma once

// 初始化板载 LED（上电默认熄灭）
void ledBegin();

// 需在主循环中持续调用：WiFi 未连接慢闪，已连接熄灭
void ledTask();

// 发送红外时调用，触发一次快闪
void ledIrFlash();
