#pragma once

#include <stdint.h>

#include "config.h"

// 设备类型决定「仿真遥控器」的键位布局，索引会写进 NVS，只能在末尾追加
#define IR_DEV_TYPE_TV     0
#define IR_DEV_TYPE_AC     1
#define IR_DEV_TYPE_FAN    2
#define IR_DEV_TYPE_LIGHT  3
#define IR_DEV_TYPE_CUSTOM 4  // 无固定布局，按键按名字平铺
#define IR_DEV_TYPE_STB    5  // 机顶盒：与电视同布局
#define IR_DEV_TYPE_BOX    6  // 网络盒子：与电视同布局
#define IR_DEV_TYPE_PROJ   7  // 投影仪：电视布局去掉数字键
#define IR_DEV_TYPE_AMP    8  // 功放：播放/音量/方向
#define IR_DEV_TYPE_DVD    9  // DVD：与功放同布局
#define IR_DEV_TYPE_HEATER 10 // 热水器
#define IR_DEV_TYPE_AIR    11 // 空气净化器
#define IR_DEV_TYPE_CAM    12 // 相机
#define IR_DEV_TYPE_MAX    13

// 键位外观：0 普通，1 电源（红），2 确定（强调）
#define IR_SLOT_NORMAL 0
#define IR_SLOT_PWR    1
#define IR_SLOT_OK     2

// 一个键位在遥控器面板上的位置，行列均从 1 开始，span 为列跨度
struct IrSlotDef {
  const char* id;     // 写进按键的键位 id，改动会导致已学按键失联，别改
  const char* label;  // 面板上显示的文字
  uint8_t row;
  uint8_t col;
  uint8_t span;
  uint8_t kind;
};

struct IrLayout {
  const char* name;
  uint8_t rows;
  uint8_t cols;
  uint8_t count;
  const IrSlotDef* slots;
};

struct IrDevice {
  char name[IR_DEV_NAME_MAX + 1];
  uint8_t type;
  // 电视：码库组索引（ir_presets.h），IR_DEV_NO_PRESET 表示没用码库、全手学
  uint8_t preset;
  // 空调：品牌索引（ir_ac.h），IR_DEV_NO_PRESET 表示手学整帧
  uint8_t acBrand;
  // 空调工作状态，点面板按钮时改这里再整帧重发
  uint8_t acPower;
  uint8_t acMode;
  uint8_t acTemp;
  uint8_t acFan;
};

// 没有绑定码库 / 空调品牌时的占位值
#define IR_DEV_NO_PRESET 0xFF

void irDevBegin();
int irDevCount();
bool irDevLoad(int i, IrDevice* out);
// 追加一个设备，已满返回 false
bool irDevAdd(const char* name, uint8_t type);
// 覆盖保存第 i 个设备（改名称、码库、空调状态都用它）
bool irDevSave(int i, const IrDevice* d);
// 删除第 i 个设备及其全部按键，后续设备前移
bool irDevRemove(int i);

int irDevTypeCount();
const char* irDevTypeName(uint8_t type);
// 该类型的键位布局，未知类型返回 nullptr
const IrLayout* irDevLayout(uint8_t type);
// 按键位 id 查布局定义，未找到返回 nullptr
const IrSlotDef* irDevFindSlot(uint8_t type, const char* id);
