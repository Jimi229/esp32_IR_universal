#include <Arduino.h>
#include <IRremoteESP8266.h>
#include <IRutils.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_log.h>
#include <stdlib.h>
#include <time.h>

#include "config.h"
#include "ir_ac.h"
#include "ir_codes.h"
#include "ir_dev.h"
#include "ir_learn.h"
#include "ir_presets.h"
#include "ir_store.h"
#include "web_ui.h"
#include "wifi_mgr.h"

static const char* TAG = "Web";

static WebServer s_server(80);
static Preferences s_prefs;
static char s_webPass[32] = WEB_PASS_DEFAULT;
static char s_webToken[48] = WEB_TOKEN_DEFAULT;

// 单份按键缓冲，避免在栈上放一份 1.2KB 的 IrButton
static IrButton s_btn;
// 一次性提示信息，渲染后清空（单用户场景足够）
static String s_msg;
// 异步扫描状态：true 表示已发起 scanNetworks(true)，等待 scanComplete
static bool s_scanStarted = false;

// ===== 页面外壳 =====

static const char kStyle[] = R"CSS(
:root{--bg:#0f1720;--card:#1a2531;--line:#2c3a49;--fg:#e6edf3;--dim:#8b9bab;--pri:#2f81f7}
*{box-sizing:border-box}
body{margin:0;padding:14px;background:var(--bg);color:var(--fg);font:14px/1.5 -apple-system,"Segoe UI","Microsoft YaHei",sans-serif}
h1{font-size:18px;margin:0 0 10px}
nav{display:flex;gap:8px;margin-bottom:12px;flex-wrap:wrap}
nav a{padding:6px 12px;border:1px solid var(--line);border-radius:6px;color:var(--fg);text-decoration:none;font-size:13px;background:#22303d}
nav a.on{background:var(--pri);border-color:var(--pri);color:#fff}
.msg{font-size:13px;color:#ffd166;margin-bottom:10px;min-height:18px}
.grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(150px,1fr));gap:10px}
.card{background:var(--card);border:1px solid var(--line);border-radius:10px;padding:10px;margin-bottom:10px}
.nm{font-size:14px;margin-bottom:2px;word-break:break-all}
.tag{font-size:12px;color:var(--dim);margin-bottom:8px}
button{width:100%;padding:8px;border-radius:6px;border:1px solid var(--line);background:#22303d;color:var(--fg);font-size:14px}
button.pri{background:var(--pri);border-color:var(--pri);color:#fff}
button.del{background:transparent;color:#ff7b72;border-color:transparent;font-size:12px;padding:2px}
label{display:block;font-size:12px;color:var(--dim);margin:8px 0 4px}
input,select{width:100%;padding:7px 9px;border-radius:6px;border:1px solid var(--line);background:#0d151d;color:var(--fg);font:13px monospace}
.row{display:flex;gap:8px;flex-wrap:wrap}
.grow{flex:1 1 120px}
.tip{font-size:12px;color:var(--dim);margin-bottom:10px}
.foot{margin-top:14px;font-size:12px;color:var(--dim)}
.foot a{color:var(--dim)}
.ap{display:block;padding:6px 8px;margin-bottom:4px;border:1px solid var(--line);border-radius:6px;background:#0d151d;color:var(--fg);text-decoration:none;font-size:13px}
a.btn{display:block;text-align:center;padding:8px;border:1px solid var(--line);border-radius:6px;background:#22303d;color:var(--fg);text-decoration:none;font-size:14px;margin-bottom:6px}
a.btn.pri{background:var(--pri);border-color:var(--pri);color:#fff}
.rc{display:grid;gap:8px;background:#0b1118;border:1px solid var(--line);border-radius:16px;padding:12px;margin-bottom:10px}
.rc form{margin:0;display:flex}
.rc button,.rc a.k,.rc div.k{width:100%;min-height:44px;display:flex;flex-direction:column;align-items:center;justify-content:center;border-radius:10px;border:1px solid var(--line);background:#22303d;color:var(--fg);font-size:14px;text-decoration:none;line-height:1.2}
.rc button:active{background:var(--pri);border-color:var(--pri);color:#fff}
.rc .pw{background:#3a1f22;border-color:#5a2b2f;color:#ff9a90}
.rc .ok{background:#1f3a2b;border-color:#2b5a41}
.rc .empty{border-style:dashed;background:transparent;color:#6b7c8c;font-size:13px}
.rc .empty span{font-size:10px;color:#4e5d6c}
summary{cursor:pointer;font-size:14px}
)CSS";

static String esc(const char* s) {
  String o;
  for (const char* p = s; p != nullptr && *p != '\0'; p++) {
    switch (*p) {
      case '<': o += F("&lt;"); break;
      case '>': o += F("&gt;"); break;
      case '&': o += F("&amp;"); break;
      case '"': o += F("&quot;"); break;
      default: o += *p; break;
    }
  }
  return o;
}

static String hexCode(uint64_t v, uint16_t bits) {
  char buf[24];
  int nybbles = (bits + 3) / 4;
  if (nybbles < 1) nybbles = 1;
  if (nybbles > 16) nybbles = 16;
  snprintf(buf, sizeof(buf), "0x%0*llX", nybbles, (unsigned long long)v);
  return String(buf);
}

// nav：0=设备 1=学码 2=手动发码 3=WiFi 4=设置
static void sendPage(const char* title, int nav, const char* refresh, const String& body) {
  String p;
  p.reserve(2048);
  p += F("<!DOCTYPE html><html lang=\"zh-CN\"><head><meta charset=\"utf-8\">");
  p += F("<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">");
  p += refresh;
  p += F("<title>");
  p += title;
  p += F("</title><style>");
  p += kStyle;
  p += F("</style></head><body><h1>万能红外遥控</h1><nav>");

  static const char* const kNavName[] = {"设备", "学码", "手动发码", "WiFi", "设置"};
  static const char* const kNavHref[] = {"/", "/learn", "/manual", "/wifi", "/settings"};
  for (int i = 0; i < 5; i++) {
    p += F("<a href=\"");
    p += kNavHref[i];
    if (i == nav) {
      p += F("\" class=\"on\">");
    } else {
      p += F("\">");
    }
    p += kNavName[i];
    p += F("</a>");
  }

  p += F("</nav><div class=\"msg\">");
  p += s_msg;
  p += F("</div>");
  p += body;
  p += F("<div class=\"foot\">固件 ");
  p += FIRMWARE_VERSION;
  p += F(" · <a href=\"/status\">运行状态</a></div></body></html>");

  s_msg = "";
  s_server.send(200, "text/html; charset=utf-8", p);
}

static void redirect(const char* to) {
  s_server.sendHeader("Location", to, true);
  s_server.send(303, "text/plain", "");
}

// 当前站点基址（协议://主机），用于拼装分享/操作链接；
// 经 Cloudflare 等反向代理时由 X-Forwarded-Proto + Host 还原外部地址。
static String siteBase() {
  String proto = s_server.header("X-Forwarded-Proto");
  if (proto != "https" && proto != "http") proto = "http";
  return proto + "://" + s_server.hostHeader();
}

// ===== 鉴权 =====

static void authBegin() {
  if (!s_prefs.begin("web", false)) {
    ESP_LOGW(TAG, "NVS 命名空间 web 打开失败，只能用默认密码 %s", WEB_PASS_DEFAULT);
    return;
  }
  String p = s_prefs.getString("pass", "");
  if (p.length() >= 4) {
    strlcpy(s_webPass, p.c_str(), sizeof(s_webPass));
    ESP_LOGI(TAG, "页面登录密码已从 NVS 加载（用户名 %s）", WEB_AUTH_USER);
  } else {
    s_prefs.putString("pass", s_webPass);
    ESP_LOGW(TAG, "NVS 无登录密码，已写入默认密码 %s", WEB_PASS_DEFAULT);
  }

  String tk = s_prefs.getString("token", "");
  if (tk.length() >= 8) {
    strlcpy(s_webToken, tk.c_str(), sizeof(s_webToken));
    ESP_LOGI(TAG, "免密令牌已从 NVS 加载");
  } else {
    s_prefs.putString("token", s_webToken);
    ESP_LOGW(TAG, "NVS 无免密令牌，已写入默认令牌（公网暴露前请更换）");
  }
}

// 从 Cookie 头里取指定 name 的值，精确比较
static bool cookieEquals(const char* name, const char* val) {
  String c = s_server.header("Cookie");
  int i = c.indexOf(String(name) + "=");
  if (i < 0) return false;
  int s = i + strlen(name) + 1;
  int e = c.indexOf(';', s);
  if (e < 0) e = c.length();
  return c.substring(s, e) == val;
}

static bool requireAuth() {
  // 热点配网期间只放行 WiFi 设置页，方便手机首次配置；其他页面仍要密码
  if (wifiMgrPortalActive() && s_server.uri().startsWith("/wifi")) return true;
  // 免密令牌：Cookie 命中直接放行；?k=<token> 命中则下发 Cookie 后放行（家人免密入口）
  if (cookieEquals("ir_auth", s_webToken)) return true;
  String k = s_server.arg("k");
  if (k.length() > 0 && k == s_webToken) {
    s_server.sendHeader("Set-Cookie",
                        String("ir_auth=") + s_webToken +
                            "; Path=/; Max-Age=31536000; HttpOnly; SameSite=Lax");
    return true;
  }
  if (s_server.authenticate(WEB_AUTH_USER, s_webPass)) return true;
  s_server.requestAuthentication(BASIC_AUTH, "IR Remote");
  return false;
}

// ===== 设备与仿真遥控器 =====

// 取设备索引参数，缺省或越界返回 -1
static int devArg(const char* name) {
  String v = s_server.arg(name);
  if (v.isEmpty()) return -1;
  int d = v.toInt();
  if (d < 0 || d >= irDevCount()) return -1;
  return d;
}

// 发码 / 删除后回到来源设备页，没有设备参数就回设备列表
static void backToDev(int d) {
  if (d >= 0 && d < irDevCount()) {
    String to = "/dev?i=";
    to += d;
    redirect(to.c_str());
  } else {
    redirect("/");
  }
}

static const char* slotClass(uint8_t kind) {
  if (kind == IR_SLOT_PWR) return "pw";
  if (kind == IR_SLOT_OK) return "ok";
  return "";
}

// 按键编码类型说明，列表里复用
static void appendBtnTag(String& out, const IrButton& b) {
  if (b.kind == 1) {
    out += F("原始时序 ");
    out += b.rawLen;
    out += F(" 点");
  } else {
    out += irProtoName(b.proto);
    out += F(" ");
    out += b.bits;
    out += F("bit");
  }
}

// 设备按键从哪来：码库 / 空调品牌 / 逐个学码
static void appendDevSource(String& out, const IrDevice& d) {
  if (d.acBrand < irAcBrandCount()) {
    out += F("空调 · ");
    out += irAcBrandName(d.acBrand);
    return;
  }
  const IrPresetSet* ps = irPresetGet(d.preset);
  if (ps != nullptr) {
    out += F("码库 ");
    out += ps->brand;
    out += ps->label;
    return;
  }
  out += F("手学按键");
}

static void handleDevices() {
  // 配网模式（没连上任何网络）时首页直接进 WiFi 设置
  if (wifiMgrPortalActive()) {
    redirect("/wifi");
    return;
  }
  if (!requireAuth()) return;

  String body;
  body += F("<div class=\"tip\">已添加 ");
  body += irDevCount();
  body += F(" / ");
  body += IR_DEV_MAX;
  body += F(" 个设备，按键 ");
  body += irStoreCount();
  body += F(" / ");
  body += IR_BTN_MAX;
  body += F(" 个。点「打开遥控」进对应设备的仿真遥控器；从码库添加的设备键位直接可用，学过的键会覆盖码库。</div>");
  body += F("<a class=\"btn pri\" href=\"/add\">+ 添加设备（码库 / 空调 / 手动）</a>");

  if (irDevCount() == 0) {
    body += F("<div class=\"tip\">还没有设备，先在下面添加一个。</div>");
  } else {
    body += F("<div class=\"grid\">");
    for (int i = 0; i < irDevCount(); i++) {
      IrDevice d;
      if (!irDevLoad(i, &d)) continue;
      body += F("<div class=\"card\"><div class=\"nm\">");
      body += esc(d.name);
      body += F("</div><div class=\"tag\">");
      body += irDevTypeName(d.type);
      body += F(" · ");
      appendDevSource(body, d);
      body += F(" · ");
      body += irStoreCountDev((uint8_t)i);
      body += F(" 个按键</div><a class=\"btn pri\" href=\"/dev?i=");
      body += i;
      body += F("\">打开遥控</a>");
      body += F("<form method=\"POST\" action=\"/dev/del\" onsubmit=\"return confirm('删除该设备及其全部按键？')\">");
      body += F("<input type=\"hidden\" name=\"i\" value=\"");
      body += i;
      body += F("\"><button class=\"del\">删除设备</button></form></div>");
    }
    body += F("</div>");
  }

  body += F("<div class=\"tip\">新设备请点上面的「添加设备」：码库里挑品牌和码组一键建成，</div>");
  body += F("<div class=\"tip\">或用空调内置品牌（温度/模式/风速由固件生成），也可以手动添加后逐个学码。</div>");

  sendPage("设备", 0, "", body);
}

static void handleDevAdd() {
  if (!requireAuth()) return;

  // 三种来源：码库码组（p）、空调内置品牌（ac）、手动添加（n + t）
  String pArg = s_server.arg("p");
  String aArg = s_server.arg("ac");
  int preset = pArg.isEmpty() ? -1 : pArg.toInt();
  int acBrand = aArg.isEmpty() ? -1 : aArg.toInt();
  if (irPresetGet(preset) == nullptr) preset = -1;
  if (acBrand < 0 || acBrand >= irAcBrandCount()) acBrand = -1;

  uint8_t type = (uint8_t)s_server.arg("t").toInt();
  if (type >= IR_DEV_TYPE_MAX) type = IR_DEV_TYPE_CUSTOM;
  // 码组自带设备类型（电视/机顶盒/投影仪…），空调走内置品牌
  if (preset >= 0) {
    type = irPresetGet(preset)->type;
  } else if (acBrand >= 0) {
    type = IR_DEV_TYPE_AC;
  }

  String name = s_server.arg("n");
  name.trim();
  if (name.isEmpty() && preset >= 0) name = irPresetGet(preset)->brand;
  if (name.isEmpty() && acBrand >= 0) name = irAcBrandName(acBrand);
  if (name.isEmpty()) {
    s_msg = "设备名称不能为空";
    redirect("/add");
    return;
  }

  if (!irDevAdd(name.c_str(), type)) {
    s_msg = String("添加失败（设备上限 ") + IR_DEV_MAX + " 个）";
    redirect("/add");
    return;
  }

  // 新设备追加在末尾，绑定码库或空调品牌、初始化空调状态
  int idx = irDevCount() - 1;
  IrDevice d;
  if (irDevLoad(idx, &d)) {
    if (preset >= 0) d.preset = (uint8_t)preset;
    if (acBrand >= 0) {
      d.acBrand = (uint8_t)acBrand;
      IrAcState st;
      irAcStateDefault(&st);
      d.acPower = st.power;
      d.acMode = st.mode;
      d.acTemp = st.temp;
      d.acFan = st.fan;
    }
    irDevSave(idx, &d);
  }

  s_msg = preset >= 0 ? (String("已从码库添加：") + name)
                      : (acBrand >= 0 ? (String("已添加空调：") + name) : (String("已添加设备：") + name));
  backToDev(idx);
}

static void handleDevDel() {
  if (!requireAuth()) return;

  int d = devArg("i");
  if (d < 0) {
    s_msg = "设备不存在";
    redirect("/");
    return;
  }

  s_msg = irDevRemove(d) ? "已删除设备及其全部按键" : "删除失败：设备不存在";
  redirect("/");
}

// 码库按键的发送表单：p=码组索引，k=组内按键索引
static void appendPresetForm(String& out, int dev, int setIdx, int keyIdx,
                             const char* label, const char* cls, const char* style) {
  out += F("<form method=\"POST\" action=\"/send\"");
  if (style != nullptr && style[0] != '\0') {
    out += ' ';
    out += style;
  }
  out += F("><input type=\"hidden\" name=\"p\" value=\"");
  out += setIdx;
  out += F("\"><input type=\"hidden\" name=\"k\" value=\"");
  out += keyIdx;
  out += F("\"><input type=\"hidden\" name=\"d\" value=\"");
  out += dev;
  out += F("\"><button class=\"");
  out += cls;
  out += F("\">");
  out += label;
  out += F("</button></form>");
}

static void appendAcHidden(String& out, int dev, const char* act) {
  out += F("<input type=\"hidden\" name=\"d\" value=\"");
  out += dev;
  out += F("\"><input type=\"hidden\" name=\"act\" value=\"");
  out += act;
  out += F("\">");
}

// 空调面板：固件按品牌协议整帧生成，按钮只改状态
static void appendAcPanel(int d, const IrDevice& dev, String& body) {
  body += F("<div class=\"card\"><div class=\"nm\">");
  body += esc(dev.name);
  body += F("</div><div class=\"tag\">空调 · ");
  body += irAcBrandName(dev.acBrand);
  body += F(" · ");
  if (dev.acPower) {
    body += dev.acTemp;
    body += F("℃ ");
    body += irAcModeName(dev.acMode);
    body += F(" ");
    body += irAcFanName(dev.acFan);
    body += F("风");
  } else {
    body += F("已关机");
  }
  body += F(" · <a href=\"/\">设备列表</a></div></div>");

  body += F("<div class=\"rc\" style=\"grid-template-columns:repeat(3,1fr)\">");

  body += F("<form method=\"POST\" action=\"/ac\" style=\"grid-row:1;grid-column:1/span 1\">");
  appendAcHidden(body, d, "power");
  body += F("<button class=\"pw\">电源</button></form>");

  body += F("<form method=\"POST\" action=\"/ac\" style=\"grid-row:1;grid-column:3/span 1\">");
  appendAcHidden(body, d, "mode");
  body += F("<button>模式<br><span style=\"font-size:11px\">");
  body += irAcModeName(dev.acMode);
  body += F("</span></button></form>");

  body += F("<form method=\"POST\" action=\"/ac\" style=\"grid-row:2;grid-column:1/span 1\">");
  appendAcHidden(body, d, "tdn");
  body += F("<button>温度-</button></form>");

  body += F("<div class=\"k\" style=\"grid-row:2;grid-column:2/span 1\">");
  body += dev.acTemp;
  body += F("℃</div>");

  body += F("<form method=\"POST\" action=\"/ac\" style=\"grid-row:2;grid-column:3/span 1\">");
  appendAcHidden(body, d, "tup");
  body += F("<button>温度+</button></form>");

  body += F("<form method=\"POST\" action=\"/ac\" style=\"grid-row:3;grid-column:1/span 3\">");
  appendAcHidden(body, d, "fan");
  body += F("<button>风速<br><span style=\"font-size:11px\">");
  body += irAcFanName(dev.acFan);
  body += F("</span></button></form>");

  body += F("</div>");

  body += F("<div class=\"tip\">整帧由固件按品牌协议生成：点温度/模式/风速会自动开机，16~30℃ 循环。</div>");
  body += F("<div class=\"tip\">觉得对不上（比如关机没反应），说明品牌协议不匹配，换个品牌添加试试。</div>");
}

static void handleDevice() {
  if (!requireAuth()) return;

  int d = devArg("i");
  IrDevice dev;
  if (d < 0 || !irDevLoad(d, &dev)) {
    s_msg = "设备不存在";
    redirect("/");
    return;
  }

  // 空调（内置品牌）：有状态的整帧面板
  if (dev.acBrand < irAcBrandCount()) {
    String body;
    appendAcPanel(d, dev, body);
    sendPage("空调遥控", 0, "", body);
    return;
  }

  const IrLayout* lay = irDevLayout(dev.type);
  int slotCount = lay != nullptr ? lay->count : 0;
  const IrPresetSet* ps = irPresetGet(dev.preset);

  String body;
  body += F("<div class=\"card\"><div class=\"nm\">");
  body += esc(dev.name);
  body += F("</div><div class=\"tag\">");
  body += irDevTypeName(dev.type);
  body += F(" · ");
  appendDevSource(body, dev);
  body += F(" · ");
  body += irStoreCountDev((uint8_t)d);
  body += F(" 个手学按键 · <a href=\"/\">设备列表</a></div></div>");

  if (slotCount > 0) {
    char area[48];
    body += F("<div class=\"rc\" style=\"grid-template-columns:repeat(");
    body += lay->cols;
    body += F(",1fr)\">");
    for (int i = 0; i < slotCount; i++) {
      const IrSlotDef& s = lay->slots[i];
      snprintf(area, sizeof(area), "style=\"grid-row:%u;grid-column:%u/span %u\"", s.row, s.col, s.span);
      int bi = irStoreFindSlot((uint8_t)d, s.id);
      int pk = ps != nullptr ? irPresetFindSlot(ps, s.id) : -1;
      if (bi >= 0) {
        // 学过的键优先，方便覆盖码库里不合适的码
        body += F("<form method=\"POST\" action=\"/send\" ");
        body += area;
        body += F("><input type=\"hidden\" name=\"i\" value=\"");
        body += bi;
        body += F("\"><input type=\"hidden\" name=\"d\" value=\"");
        body += d;
        body += F("\"><button class=\"");
        body += slotClass(s.kind);
        body += F("\">");
        body += s.label;
        body += F("</button></form>");
      } else if (pk >= 0) {
        appendPresetForm(body, d, dev.preset, pk, s.label, slotClass(s.kind), area);
      } else {
        body += F("<a class=\"k empty\" ");
        body += area;
        body += F(" href=\"/learn?dev=");
        body += d;
        body += F("&slot=");
        body += s.id;
        body += F("\">");
        body += s.label;
        body += F("<span>学习</span></a>");
      }
    }
    body += F("</div>");
  }

  // 其他按键：手学的未绑定键 + 码库里没落到面板上的键
  String other;
  int otherCount = 0;
  for (int i = 0; i < irStoreCount(); i++) {
    if (!irStoreLoadMeta(i, &s_btn)) continue;
    if (s_btn.dev != d || s_btn.slot[0] != '\0') continue;
    otherCount++;
    other += F("<form method=\"POST\" action=\"/send\"><input type=\"hidden\" name=\"i\" value=\"");
    other += i;
    other += F("\"><input type=\"hidden\" name=\"d\" value=\"");
    other += d;
    other += F("\"><button class=\"pri\">");
    other += esc(s_btn.name);
    other += F("</button></form>");
  }
  if (ps != nullptr) {
    for (int k = 0; k < ps->count; k++) {
      if (ps->keys[k].slot[0] != '\0') continue;
      otherCount++;
      appendPresetForm(other, d, dev.preset, k, ps->keys[k].name, "pri", "");
    }
  }

  body += F("<div class=\"card\"><div class=\"nm\">其他按键</div><div class=\"tag\">");
  body += slotCount == 0 ? F("自定义设备，所有按键都在这里")
                         : F("码库里没落到面板上的键 + 手动发码存下的键");
  body += F("</div>");
  if (otherCount == 0) {
    body += F("<div class=\"tag\">暂无</div>");
  } else {
    body += F("<div class=\"grid\">");
    body += other;
    body += F("</div>");
  }
  body += F("<a class=\"btn\" style=\"margin-top:8px\" href=\"/learn?dev=");
  body += d;
  body += F("\">学习新按键</a></div>");

  body += F("<details class=\"card\"><summary>按键管理（手学 ");
  body += irStoreCountDev((uint8_t)d);
  body += F(" 个）</summary>");
  if (ps != nullptr) {
    body += F("<div class=\"tag\" style=\"margin-top:8px\">码库：");
    body += ps->brand;
    body += ps->label;
    body += F("，共 ");
    body += ps->count;
    body += F(" 个按键，学过的键优先用学到的码</div>");
  }
  for (int i = 0; i < irStoreCount(); i++) {
    if (!irStoreLoadMeta(i, &s_btn)) continue;
    if (s_btn.dev != d) continue;
    body += F("<div class=\"row\" style=\"align-items:center;margin-top:10px\"><div class=\"grow\"><div class=\"nm\">");
    body += esc(s_btn.name);
    body += F("</div><div class=\"tag\">");
    const IrSlotDef* sd = irDevFindSlot(dev.type, s_btn.slot);
    if (sd != nullptr) {
      body += F("键位 ");
      body += sd->label;
      body += F(" · ");
    }
    appendBtnTag(body, s_btn);
    body += F("</div></div><div class=\"grow\"><form method=\"POST\" action=\"/del\">");
    body += F("<input type=\"hidden\" name=\"i\" value=\"");
    body += i;
    body += F("\"><input type=\"hidden\" name=\"d\" value=\"");
    body += d;
    body += F("\"><button class=\"del\">删除</button></form></div></div>");
  }
  body += F("</details>");

  sendPage("遥控器", 0, "", body);
}

// 空调按键：改状态 → 存盘 → 整帧重发
static void handleAc() {
  if (!requireAuth()) return;

  int d = devArg("d");
  IrDevice dev;
  if (d < 0 || !irDevLoad(d, &dev) || dev.acBrand >= irAcBrandCount()) {
    s_msg = "空调设备不存在";
    redirect("/");
    return;
  }

  IrAcState st;
  st.power = dev.acPower;
  st.mode = dev.acMode;
  st.temp = dev.acTemp;
  st.fan = dev.acFan;

  String act = s_server.arg("act");
  if (act == "power") {
    st.power = st.power ? 0 : 1;
  } else if (act == "tup") {
    if (st.temp < 30) st.temp++;
    st.power = 1;
  } else if (act == "tdn") {
    if (st.temp > 16) st.temp--;
    st.power = 1;
  } else if (act == "mode") {
    st.mode = irAcNextMode(st.mode);
    st.power = 1;
  } else if (act == "fan") {
    st.fan = irAcNextFan(st.fan);
    st.power = 1;
  }

  dev.acPower = st.power;
  dev.acMode = st.mode;
  dev.acTemp = st.temp;
  dev.acFan = st.fan;
  irDevSave(d, &dev);

  bool ok = irAcSend(dev.acBrand, st);
  if (!ok) {
    s_msg = "发送失败：该品牌协议不支持这组参数";
  } else if (!st.power) {
    s_msg = "已发送：关机";
  } else {
    s_msg = String("已发送：") + st.temp + "℃ " + irAcModeName(st.mode) + " " + irAcFanName(st.fan) + "风";
  }
  backToDev(d);
}

// 添加设备：先选设备类型，再看该类型能用码库还是得手动学码
static void handleAdd() {
  if (!requireAuth()) return;

  String kind = s_server.arg("kind");
  int t = s_server.arg("t").toInt();
  // 没带 b 表示还没选品牌（toInt() 对空串返回 0，会把第一个品牌当成选中）
  String bArg = s_server.arg("b");
  int b = bArg.isEmpty() ? -1 : bArg.toInt();

  String body;
  if (kind == "lib") {
    if (t < 0 || t >= irDevTypeCount()) {
      s_msg = "设备类型不存在";
      redirect("/add");
      return;
    }
    if (b < 0) {
      // 该类型下的码库品牌列表
      int brands = irPresetBrandCount((uint8_t)t);
      body += F("<div class=\"card\"><div class=\"nm\">");
      body += irDevTypeName((uint8_t)t);
      body += F("（码库）</div><div class=\"tag\">按品牌列出现成码组，测通一组就能整台建成，不用逐个学码。</div>");
      if (brands == 0) {
        body += F("<div class=\"tag\">这个类型暂时没有现成码组，用「手动添加」后逐个学码。</div>");
      } else {
        body += F("<div class=\"grid\">");
        for (int i = 0; i < brands; i++) {
          body += F("<a class=\"btn\" href=\"/add?kind=lib&t=");
          body += t;
          body += F("&b=");
          body += i;
          body += F("\">");
          body += irPresetBrandName((uint8_t)t, i);
          body += F("（");
          body += irPresetBrandSetCount((uint8_t)t, i);
          body += F(" 组）</a>");
        }
        body += F("</div>");
      }
      body += F("</div>");
    } else {
      // 某品牌下的全部候选码组：先测电源，再建成设备
      const char* brandName = irPresetBrandName((uint8_t)t, b);
      int sets = irPresetBrandSetCount((uint8_t)t, b);
      if (sets == 0) {
        s_msg = "品牌不存在";
        redirect("/add");
        return;
      }
      body += F("<div class=\"card\"><div class=\"nm\">");
      body += brandName;
      body += F(" · ");
      body += irDevTypeName((uint8_t)t);
      body += F("</div><div class=\"tag\">先点「测试电源」：设备有反应的那组就是对的，再点「用这组创建」。</div></div>");
      for (int n = 0; n < sets; n++) {
        int idx = irPresetBrandSet((uint8_t)t, b, n);
        if (idx < 0) continue;
        const IrPresetSet* ps = irPresetGet(idx);
        int powerKey = irPresetFindSlot(ps, "pwr");
        int mapped = 0;
        for (int k = 0; k < ps->count; k++) {
          if (ps->keys[k].slot[0] != '\0') mapped++;
        }
        body += F("<div class=\"card\"><div class=\"nm\">");
        body += ps->label;
        body += F("</div><div class=\"tag\">");
        body += ps->count;
        body += F(" 个按键 · 面板对上 ");
        body += mapped;
        body += F(" 个键位</div><div class=\"row\">");
        if (powerKey >= 0) {
          body += F("<form class=\"grow\" method=\"POST\" action=\"/preset/test\">");
          body += F("<input type=\"hidden\" name=\"p\" value=\"");
          body += idx;
          body += F("\"><input type=\"hidden\" name=\"k\" value=\"");
          body += powerKey;
          body += F("\"><input type=\"hidden\" name=\"t\" value=\"");
          body += t;
          body += F("\"><input type=\"hidden\" name=\"b\" value=\"");
          body += b;
          body += F("\"><button class=\"grow\">测试电源</button></form>");
        }
        body += F("<form class=\"grow\" method=\"POST\" action=\"/dev/add\">");
        body += F("<input type=\"hidden\" name=\"p\" value=\"");
        body += idx;
        body += F("\"><button class=\"pri grow\">用这组创建</button></form></div></div>");
      }
    }
    body += F("<a class=\"btn\" href=\"/add\">← 返回添加页</a>");
  } else if (kind == "ac") {
    if (b < 0) {
      body += F("<div class=\"card\"><div class=\"nm\">空调（内置品牌）</div>");
      body += F("<div class=\"tag\">整帧按品牌协议生成，选品牌后再挑型号；同一品牌型号不同就是帧里几个位不同。</div><div class=\"grid\">");
      for (int i = 0; i < irAcTopBrandCount(); i++) {
        int idx = irAcTopBrandIndex(i);
        if (idx < 0) continue;
        body += F("<a class=\"btn\" href=\"/add?kind=ac&b=");
        body += idx;
        body += F("\">");
        body += irAcBrandName(idx);
        body += F("<br><span style=\"font-size:11px;color:#8b9bab\">");
        body += irAcVariantCount(idx);
        body += F(" 个型号</span></a>");
      }
      body += F("</div></div><a class=\"btn\" href=\"/add\">← 返回添加页</a>");
    } else {
      if (b >= irAcBrandCount()) {
        s_msg = "空调品牌不存在";
        redirect("/add");
        return;
      }
      body += F("<div class=\"card\"><div class=\"nm\">");
      body += irAcBrandName(b);
      body += F("</div><div class=\"tag\">对不上就换一个型号试：先用第一个型号建一台，点电源看空调有没有反应。</div></div>");
      for (int n = 0; n < irAcVariantCount(b); n++) {
        int idx = irAcVariantIndex(b, n);
        if (idx < 0) continue;
        body += F("<div class=\"card\"><div class=\"nm\">");
        body += irAcBrandName(idx);
        body += F("</div><form method=\"POST\" action=\"/dev/add\">");
        body += F("<input type=\"hidden\" name=\"ac\" value=\"");
        body += idx;
        body += F("\"><label>设备名称</label><input name=\"n\" maxlength=\"");
        body += IR_DEV_NAME_MAX;
        body += F("\" value=\"");
        body += irAcBrandName(idx);
        body += F("\"><button class=\"pri\" style=\"margin-top:10px\">用这个型号添加</button></form></div>");
      }
      body += F("<a class=\"btn\" href=\"/add?kind=ac\">← 返回品牌列表</a>");
    }
  } else if (kind == "new") {
    // 手动添加：码库里没有的电器，先建空设备再逐个学键
    if (t < 0 || t >= irDevTypeCount()) t = IR_DEV_TYPE_CUSTOM;
    body += F("<div class=\"card\"><div class=\"nm\">手动添加（学码）</div>");
    body += F("<div class=\"tag\">先建空设备，再用原遥控器逐个学键；键位按所选类型的遥控器面板摆放。</div>");
    body += F("<form method=\"POST\" action=\"/dev/add\">");
    body += F("<label>设备名称</label><input name=\"n\" required maxlength=\"");
    body += IR_DEV_NAME_MAX;
    body += F("\" placeholder=\"例如：客厅电视\">");
    body += F("<label>遥控器类型</label><select name=\"t\">");
    for (int i = 0; i < irDevTypeCount(); i++) {
      body += F("<option value=\"");
      body += i;
      body += F("\"");
      if (i == t) body += F(" selected");
      body += F(">");
      body += irDevTypeName(i);
      body += F("</option>");
    }
    body += F("</select><button class=\"pri\" style=\"margin-top:10px\">添加设备</button></form></div>");
    body += F("<a class=\"btn\" href=\"/add\">← 返回添加页</a>");
  } else {
    body += F("<div class=\"tip\">先选设备类型：有码库的直接整台建成，没有的建好后逐个学键。</div>");
    body += F("<div class=\"grid\">");
    for (int i = 0; i < irDevTypeCount(); i++) {
      int brands = i == IR_DEV_TYPE_AC ? irAcTopBrandCount() : irPresetBrandCount((uint8_t)i);
      body += F("<a class=\"btn\" href=\"/add?kind=");
      body += (i == IR_DEV_TYPE_AC) ? "ac" : (brands > 0 ? "lib&t=" : "new&t=");
      if (i != IR_DEV_TYPE_AC) body += i;
      body += F("\">");
      body += irDevTypeName(i);
      body += F("<br><span style=\"font-size:11px;color:#8b9bab\">");
      if (brands > 0) {
        body += F("码库 ");
        body += brands;
        body += F(" 个品牌");
      } else {
        body += F("手动学码");
      }
      body += F("</span></a>");
    }
    body += F("</div>");
    body += F("<div class=\"tip\" style=\"margin-top:10px\">空调的温度/模式/风速由固件按品牌协议生成；其他类型套用码库后，</div>");
    body += F("<div class=\"tip\">面板上缺的键可以单独学，学过的键优先用学到的码。</div>");
  }

  sendPage("添加设备", 0, "", body);
}

static void handlePresetTest() {
  if (!requireAuth()) return;

  int p = s_server.arg("p").toInt();
  int k = s_server.arg("k").toInt();
  int t = s_server.arg("t").toInt();
  int b = s_server.arg("b").toInt();

  const IrPresetSet* ps = irPresetGet(p);
  if (ps == nullptr || k < 0 || k >= ps->count) {
    s_msg = "码组不存在";
  } else {
    s_msg = irPresetSend(ps, k) ? (String("已发送测试码：") + ps->keys[k].name + "，设备有反应就用这组创建")
                                : "测试发送失败";
  }

  String to = "/add?kind=lib&t=";
  to += t;
  to += "&b=";
  to += b;
  redirect(to.c_str());
}

static void handleSend() {
  if (!requireAuth()) return;

  int d = devArg("d");

  // 码库按键：p=码组索引 k=组内按键索引
  String pArg = s_server.arg("p");
  if (!pArg.isEmpty()) {
    int p = pArg.toInt();
    int k = s_server.arg("k").toInt();
    const IrPresetSet* ps = irPresetGet(p);
    if (ps == nullptr || k < 0 || k >= ps->count) {
      s_msg = "码库按键不存在";
    } else {
      bool ok = irPresetSend(ps, k);
      s_msg = ok ? (String("已发送：") + ps->keys[k].name) : (String("发送失败：") + ps->keys[k].name);
    }
    backToDev(d);
    return;
  }

  int i = s_server.arg("i").toInt();
  if (!irStoreLoad(i, &s_btn)) {
    s_msg = "按键不存在";
    backToDev(d);
    return;
  }

  bool ok = (s_btn.kind == 1) ? irSendRawFrame(s_btn.raw, s_btn.rawLen, s_btn.freq)
                              : irSendProto(s_btn.proto, s_btn.code, s_btn.bits);
  s_msg = ok ? (String("已发送：") + s_btn.name) : (String("发送失败：") + s_btn.name);
  backToDev(d);
}

static void handleDel() {
  if (!requireAuth()) return;

  int d = devArg("d");
  int i = s_server.arg("i").toInt();
  s_msg = irStoreRemove(i) ? "已删除一个按键" : "删除失败：按键不存在";
  backToDev(d);
}

// ===== 学码 =====

// 学码流程要带着「设备 + 键位」走完（刷新、开始、取消、保存），拼成查询串
static String learnQuery(int dev, const String& slot) {
  String q;
  if (dev >= 0) {
    q = "?dev=";
    q += dev;
  }
  if (!slot.isEmpty()) {
    q += q.isEmpty() ? "?slot=" : "&slot=";
    q += slot;
  }
  return q;
}

static void appendLearnHidden(String& out, int dev, const String& slot) {
  if (dev >= 0) {
    out += F("<input type=\"hidden\" name=\"dev\" value=\"");
    out += dev;
    out += F("\">");
  }
  if (!slot.isEmpty()) {
    out += F("<input type=\"hidden\" name=\"slot\" value=\"");
    out += slot;
    out += F("\">");
  }
}

static void handleLearn() {
  if (!requireAuth()) return;

  int dev = devArg("dev");
  IrDevice devInfo;
  bool hasDev = dev >= 0 && irDevLoad(dev, &devInfo);

  String slot = s_server.arg("slot");
  slot.trim();
  const IrSlotDef* slotDef = hasDev ? irDevFindSlot(devInfo.type, slot.c_str()) : nullptr;
  String slotId = slotDef != nullptr ? String(slotDef->id) : String("");

  const char* refresh = "";
  String body;

  body += F("<div class=\"card\"><div class=\"nm\">学习目标</div><div class=\"tag\">");
  if (hasDev) {
    body += esc(devInfo.name);
    body += F(" · ");
    body += irDevTypeName(devInfo.type);
    if (slotDef != nullptr) {
      body += F(" · 键位「");
      body += slotDef->label;
      body += F("」");
    } else {
      body += F(" · 新按键（不进面板键位）");
    }
  } else {
    body += F("未选择设备，保存后按键不会出现在任何遥控器上");
  }
  body += F("</div></div>");

  if (irLearnActive()) {
    refresh = "<meta http-equiv=\"refresh\" content=\"1\">";
    body += F("<div class=\"card\"><div class=\"nm\">正在等待红外信号…</div>");
    body += F("<div class=\"tag\">把遥控器对准接收头，按下要学习的键。最多等 ");
    body += (unsigned long)(IR_LEARN_TIMEOUT_MS / 1000);
    body += F(" 秒，本页每秒自动刷新。</div>");
    body += F("<form method=\"POST\" action=\"/learn/cancel\">");
    appendLearnHidden(body, dev, slotId);
    body += F("<button>取消</button></form></div>");
  } else if (irLearnDone()) {
    const IrLearnResult& r = irLearnResult();

    body += F("<div class=\"card\"><div class=\"nm\">已收到信号</div>");
    body += F("<div class=\"tag\">协议：");
    body += r.decoded ? typeToString((decode_type_t)r.proto) : String("未识别（库外协议）");
    body += F("</div>");

    if (r.decoded) {
      body += F("<div class=\"tag\">编码：");
      body += hexCode(r.code, r.bits);
      body += F(" / ");
      body += r.bits;
      body += F(" bit</div>");
    }

    body += F("<div class=\"tag\">原始时序：");
    body += r.rawLen;
    body += F(" 点 · 载波 ");
    body += r.freq;
    body += F("kHz</div>");

    body += F("<form method=\"POST\" action=\"/learn/save\">");
    appendLearnHidden(body, dev, slotId);
    body += F("<label>按键名称</label><input name=\"name\" maxlength=\"");
    body += IR_BTN_NAME_MAX;
    body += F("\" required placeholder=\"例如：客厅电视-电源\"");
    if (slotDef != nullptr) {
      body += F(" value=\"");
      body += slotDef->label;
      body += F("\"");
    }
    body += F(">");
    body += F("<div class=\"row\" style=\"margin-top:10px\">");
    if (r.decoded && irProtoIndexByType(r.proto) >= 0) {
      body += F("<button class=\"pri grow\" name=\"kind\" value=\"0\">存为协议编码</button>");
    }
    if (r.rawLen > 0) {
      body += F("<button class=\"pri grow\" name=\"kind\" value=\"1\">存为原始时序</button>");
    }
    body += F("</div></form>");
    body += F("<form method=\"POST\" action=\"/learn/start\" style=\"margin-top:8px\">");
    appendLearnHidden(body, dev, slotId);
    body += F("<button>重新学习</button></form></div>");
  } else {
    body += F("<div class=\"card\"><div class=\"nm\">学码</div>");
    body += F("<div class=\"tag\">点下面的按钮后，");
    body += (unsigned long)(IR_LEARN_TIMEOUT_MS / 1000);
    body += F(" 秒内用原遥控器对着接收头按一下要学习的键。");
    body += F("能识别协议的存成编码更省空间，识别不了的按原始时序原样重放。</div>");
    body += F("<form method=\"POST\" action=\"/learn/start\">");
    appendLearnHidden(body, dev, slotId);
    body += F("<button class=\"pri\">开始学习</button></form></div>");
  }

  sendPage("学码", 1, refresh, body);
}

static void handleLearnStart() {
  if (!requireAuth()) return;
  int dev = devArg("dev");
  String slot = s_server.arg("slot");
  slot.trim();
  irLearnStart();
  String to = "/learn";
  to += learnQuery(dev, slot);
  redirect(to.c_str());
}

static void handleLearnCancel() {
  if (!requireAuth()) return;
  int dev = devArg("dev");
  String slot = s_server.arg("slot");
  slot.trim();
  irLearnCancel();
  String to = "/learn";
  to += learnQuery(dev, slot);
  redirect(to.c_str());
}

static void handleLearnSave() {
  if (!requireAuth()) return;

  int dev = devArg("dev");
  String slot = s_server.arg("slot");
  slot.trim();

  String to = "/learn";
  to += learnQuery(dev, slot);

  if (!irLearnDone()) {
    s_msg = "没有可保存的学习结果";
    redirect(to.c_str());
    return;
  }

  String name = s_server.arg("name");
  name.trim();
  if (name.isEmpty()) {
    s_msg = "按键名称不能为空";
    redirect(to.c_str());
    return;
  }

  const IrLearnResult& r = irLearnResult();
  int kind = s_server.arg("kind").toInt();

  memset(&s_btn, 0, sizeof(s_btn));
  strlcpy(s_btn.name, name.c_str(), sizeof(s_btn.name));
  strlcpy(s_btn.slot, slot.c_str(), sizeof(s_btn.slot));
  s_btn.dev = dev >= 0 ? (uint8_t)dev : 0;
  s_btn.freq = r.freq;

  if (kind == 0) {
    int idx = irProtoIndexByType(r.proto);
    if (!r.decoded || idx < 0) {
      s_msg = "该协议不在内置码库，无法按编码保存";
      redirect(to.c_str());
      return;
    }
    s_btn.kind = 0;
    s_btn.proto = (uint8_t)idx;
    s_btn.code = r.code;
    s_btn.bits = r.bits;
  } else {
    if (r.rawLen == 0) {
      s_msg = "没有原始时序可保存";
      redirect(to.c_str());
      return;
    }
    s_btn.kind = 1;
    s_btn.rawLen = r.rawLen;
    memcpy(s_btn.raw, r.raw, (size_t)r.rawLen * sizeof(uint16_t));
  }

  // 同一键位重复学习时，先删掉旧按键，避免一个键位两个码
  if (!slot.isEmpty()) {
    int old = irStoreFindSlot((uint8_t)s_btn.dev, slot.c_str());
    if (old >= 0) irStoreRemove(old);
  }

  if (irStoreAdd(&s_btn)) {
    s_msg = String("已保存：") + name;
  } else {
    s_msg = String("保存失败（可能已达上限 ") + IR_BTN_MAX + " 个）";
  }
  if (dev >= 0) {
    backToDev(dev);
  } else {
    redirect("/");
  }
}

// ===== 手动发码 =====

static void handleManual() {
  if (!requireAuth()) return;

  String body;
  body += F("<div class=\"card\"><div class=\"nm\">内置协议码库</div>");
  body += F("<div class=\"tag\">选协议并填编码，位数留空用协议默认值。编码填十六进制，可带 0x。</div>");
  body += F("<form method=\"POST\" action=\"/manual/submit\">");
  body += F("<label>协议</label><select name=\"p\">");
  for (int i = 0; i < irProtoCount(); i++) {
    body += F("<option value=\"");
    body += i;
    body += F("\">");
    body += irProtoName(i);
    body += F("（默认 ");
    body += irProtoDefaultBits(i);
    body += F(" bit）</option>");
  }
  body += F("</select>");
  body += F("<div class=\"row\"><div class=\"grow\"><label>编码（十六进制）</label>");
  body += F("<input name=\"c\" required placeholder=\"0x20DF10EF\"></div>");
  body += F("<div class=\"grow\"><label>位数（留空用默认）</label>");
  body += F("<input name=\"b\" placeholder=\"32\"></div></div>");
  body += F("<label>名称（保存为按键时必填）</label>");
  body += F("<input name=\"n\" maxlength=\"");
  body += IR_BTN_NAME_MAX;
  body += F("\" placeholder=\"例如：电视-电源\">");
  body += F("<label>保存到设备</label><select name=\"dev\">");
  for (int i = 0; i < irDevCount(); i++) {
    IrDevice d;
    if (!irDevLoad(i, &d)) continue;
    body += F("<option value=\"");
    body += i;
    body += F("\">");
    body += esc(d.name);
    body += F("（");
    body += irDevTypeName(d.type);
    body += F("）</option>");
  }
  body += F("</select>");
  body += F("<div class=\"row\" style=\"margin-top:10px\">");
  body += F("<button class=\"pri grow\" name=\"op\" value=\"send\">发送</button>");
  body += F("<button class=\"grow\" name=\"op\" value=\"save\">发送并保存</button>");
  body += F("</div></form></div>");

  body += F("<div class=\"card\"><div class=\"nm\">格力空调（内置预设）</div>");
  body += F("<div class=\"tag\">型号 YAW1F，制冷 ");
  body += GREE_TARGET_TEMP;
  body += F("℃，自动风，连发 2 帧。</div>");
  body += F("<div class=\"row\"><form class=\"grow\" method=\"POST\" action=\"/gree\">");
  body += F("<input type=\"hidden\" name=\"on\" value=\"1\">");
  body += F("<button class=\"pri\">开机</button></form>");
  body += F("<form class=\"grow\" method=\"POST\" action=\"/gree\">");
  body += F("<input type=\"hidden\" name=\"on\" value=\"0\">");
  body += F("<button>关机</button></form></div></div>");

  sendPage("手动发码", 2, "", body);
}

static void handleManualSubmit() {
  if (!requireAuth()) return;

  int dev = devArg("dev");

  int p = s_server.arg("p").toInt();
  if (p < 0 || p >= irProtoCount()) {
    s_msg = "协议索引无效";
    redirect("/manual");
    return;
  }

  String cs = s_server.arg("c");
  cs.trim();
  if (cs.startsWith("0x") || cs.startsWith("0X")) cs = cs.substring(2);
  if (cs.isEmpty()) {
    s_msg = "编码不能为空";
    redirect("/manual");
    return;
  }
  uint64_t code = strtoull(cs.c_str(), nullptr, 16);

  uint16_t bits = (uint16_t)s_server.arg("b").toInt();
  if (bits == 0 || bits > 64) bits = irProtoDefaultBits(p);

  bool ok = irSendProto(p, code, bits);

  if (s_server.arg("op") == "save") {
    String name = s_server.arg("n");
    name.trim();
    if (name.isEmpty()) {
      s_msg = "保存为按键需要填写名称";
      redirect("/manual");
      return;
    }

    memset(&s_btn, 0, sizeof(s_btn));
    strlcpy(s_btn.name, name.c_str(), sizeof(s_btn.name));
    s_btn.dev = dev >= 0 ? (uint8_t)dev : 0;
    s_btn.kind = 0;
    s_btn.proto = (uint8_t)p;
    s_btn.code = code;
    s_btn.bits = bits;
    s_btn.freq = IR_LEARN_FREQ_KHZ;

    if (irStoreAdd(&s_btn)) {
      s_msg = String("已发送并保存：") + name;
    } else {
      s_msg = String("已发送，但保存失败（可能已达上限 ") + IR_BTN_MAX + " 个）";
    }
  } else {
    s_msg = ok ? (String("已发送 ") + irProtoName(p)) : "发送失败";
  }

  // 发送并保存后直接回该设备的遥控器，方便马上接着用
  if (s_server.arg("op") == "save" && dev >= 0) {
    backToDev(dev);
    return;
  }
  redirect("/manual");
}

static void handleGree() {
  if (!requireAuth()) return;

  bool on = s_server.arg("on") == "1";
  irSendGreeAc(on, GREE_TARGET_TEMP);
  s_msg = on ? "已发送格力空调开机" : "已发送格力空调关机";
  redirect("/manual");
}

// ===== WiFi 设置 =====

static String wifiStateText() {
  String t;
  if (wifiMgrConnected()) {
    t = "已连接 ";
    t += WiFi.SSID();
    t += "，IP ";
    t += WiFi.localIP().toString();
    t += "，RSSI ";
    t += WiFi.RSSI();
    t += " dBm";
  } else if (wifiMgrPortalActive()) {
    t = "尚未联网，已开热点 ";
    t += wifiMgrPortalSSID();
    t += "（无密码），手机连上后打开 http://192.168.4.1/";
  } else {
    t = "正在连接已保存的 WiFi…";
  }
  return t;
}

static void handleWifiState() {
  if (!requireAuth()) return;
  s_server.send(200, "text/plain; charset=utf-8", wifiStateText());
}

static void handleWifi() {
  if (!requireAuth()) return;

  String body;
  body += F("<div class=\"card\"><div class=\"nm\">当前状态</div><div class=\"tag\" id=\"st\">");
  body += wifiStateText();
  body += F("</div></div>");

  body += F("<div class=\"card\"><div class=\"nm\">已保存的网络</div><div class=\"tag\">最多 ");
  body += WIFI_CRED_MAX;
  body += F(" 组，上电优先连上次连接成功的那组；全都连不上会自动开热点配网。</div>");
  if (wifiMgrCredCount() == 0) {
    body += F("<div class=\"tag\">暂无已保存网络</div>");
  }
  for (int i = 0; i < wifiMgrCredCount(); i++) {
    body += F("<div class=\"row\" style=\"align-items:center;margin-bottom:6px\"><div class=\"grow\">");
    body += esc(wifiMgrCredSSID(i));
    body += F("</div><form method=\"POST\" action=\"/wifi/del\">");
    body += F("<input type=\"hidden\" name=\"ssid\" value=\"");
    body += esc(wifiMgrCredSSID(i));
    body += F("\"><button class=\"del\">删除</button></form></div>");
  }
  body += F("</div>");

  body += F("<div class=\"card\"><div class=\"nm\">添加网络</div>");
  body += F("<form method=\"POST\" action=\"/wifi/save\">");
  body += F("<label>SSID</label><input name=\"ssid\" id=\"ssid\" required placeholder=\"也可点下方扫描结果填入\">");
  body += F("<label>密码（开放网络留空）</label><input name=\"pass\" type=\"password\">");
  body += F("<div class=\"row\" style=\"margin-top:10px\"><button class=\"pri grow\">保存并连接</button>");
  body += F("<button type=\"button\" class=\"grow\" onclick=\"scanAps()\">扫描周边 WiFi</button></div></form>");
  body += F("<div id=\"aps\" class=\"tip\" style=\"margin-top:8px\"></div></div>");

  body += F("<script>");
  body += F("function scanAps(){var b=document.getElementById('aps');b.textContent='扫描中…';");
  body += F("(function p(){fetch('/wifi/scan').then(function(r){return r.json()}).then(function(d){");
  body += F("if(d.scanning){setTimeout(p,500);return;}");
  body += F("var l=d.networks||[];b.innerHTML='';if(!l.length){b.textContent='未发现 WiFi';return;}");
  body += F("l.sort(function(x,y){return y.rssi-x.rssi}).forEach(function(a){");
  body += F("var e=document.createElement('a');e.className='ap';e.href='#';");
  body += F("e.textContent=(a.ssid||'(隐藏网络)')+'  '+a.rssi+' dBm';");
  body += F("e.onclick=function(ev){ev.preventDefault();document.getElementById('ssid').value=a.ssid;};");
  body += F("b.appendChild(e);});}).catch(function(){b.textContent='扫描失败';});})();}");
  // 页面加载自动扫一次（预扫描），不用手动点按钮
  body += F("scanAps();");
  body += F("setInterval(function(){fetch('/wifi/state').then(function(r){return r.text()})");
  body += F(".then(function(t){document.getElementById('st').textContent=t;}).catch(function(){});},3000);");
  body += F("</script>");

  sendPage("WiFi 设置", 3, "", body);
}

static void handleWifiScan() {
  if (!requireAuth()) return;

  // 异步扫描：scanNetworks(true) 立即返回，扫描在后台跑，主循环不阻塞，
  // AP 信标不中断——否则配网热点（AP_STA）下同步扫描会让手机掉线。
  if (!s_scanStarted) {
    WiFi.scanDelete();
    WiFi.scanNetworks(true);
    s_scanStarted = true;
    s_server.send(200, "application/json", "{\"scanning\":true}");
    return;
  }

  int n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING) {
    s_server.send(200, "application/json", "{\"scanning\":true}");
    return;
  }
  s_scanStarted = false;

  String json = "{\"scanning\":false,\"networks\":[";
  if (n > 0) {
    for (int i = 0; i < n; i++) {
      String ssid = WiFi.SSID(i);
      ssid.replace("\\", "\\\\");
      ssid.replace("\"", "\\\"");
      if (i > 0) json += ",";
      json += "{\"ssid\":\"";
      json += ssid;
      json += "\",\"rssi\":";
      json += WiFi.RSSI(i);
      json += "}";
    }
  }
  json += "]}";
  WiFi.scanDelete();
  s_server.send(200, "application/json", json);
}

static void handleWifiSave() {
  if (!requireAuth()) return;

  String ssid = s_server.arg("ssid");
  ssid.trim();
  if (ssid.isEmpty()) {
    s_msg = "SSID 不能为空";
    redirect("/wifi");
    return;
  }

  String pass = s_server.arg("pass");
  wifiMgrCredAdd(ssid.c_str(), pass.c_str());
  wifiMgrRequestReconnect();
  s_msg = String("已保存：") + ssid + "，正在尝试连接";
  redirect("/wifi");
}

static void handleWifiDel() {
  if (!requireAuth()) return;

  String ssid = s_server.arg("ssid");
  s_msg = wifiMgrCredRemove(ssid.c_str()) ? (String("已删除：") + ssid) : "删除失败：网络不存在";
  redirect("/wifi");
}

// ===== 状态 =====

// 管理员更换免密令牌：/token?new=<新令牌>（必须用 Basic Auth 管理员密码，Cookie 无效）
static void handleToken() {
  if (!s_server.authenticate(WEB_AUTH_USER, s_webPass)) {
    s_server.requestAuthentication(BASIC_AUTH, "IR Remote");
    return;
  }
  String nt = s_server.arg("new");
  nt.trim();
  if (nt.length() < 8) {
    s_msg = "令牌至少 8 位";
    redirect("/settings");
    return;
  }
  strlcpy(s_webToken, nt.c_str(), sizeof(s_webToken));
  Preferences p;
  if (p.begin("web", false)) {
    p.putString("token", s_webToken);
    p.end();
  }
  s_msg = String("令牌已更新，旧链接与旧 Cookie 已失效");
  redirect("/settings");
}

// 管理员修改登录密码：/pass?new=<新密码>（必须用 Basic Auth 当前密码，Cookie 无效）
static void handleChangePass() {
  if (!s_server.authenticate(WEB_AUTH_USER, s_webPass)) {
    s_server.requestAuthentication(BASIC_AUTH, "IR Remote");
    return;
  }
  String np = s_server.arg("new");
  np.trim();
  if (np.length() < 8) {
    s_msg = "密码至少 8 位";
    redirect("/settings");
    return;
  }
  strlcpy(s_webPass, np.c_str(), sizeof(s_webPass));
  Preferences p;
  if (p.begin("web", false)) {
    p.putString("pass", s_webPass);
    p.end();
  }
  s_msg = "密码已更新，旧密码已失效";
  redirect("/settings");
}

static void handleStatus() {
  if (!requireAuth()) return;

  String t;
  t += "固件: ";
  t += FIRMWARE_VERSION;
  t += "\n";
  t += "WiFi: ";
  if (WiFi.status() == WL_CONNECTED) {
    t += "已连接 ";
    t += WiFi.SSID();
    t += " / IP ";
    t += WiFi.localIP().toString();
    t += " / RSSI ";
    t += WiFi.RSSI();
    t += " dBm\n";
  } else {
    t += "未连接\n";
    if (wifiMgrPortalActive()) {
      t += "配网热点: ";
      t += wifiMgrPortalSSID();
      t += " / http://192.168.4.1\n";
    }
  }
  t += "MAC: ";
  t += WiFi.macAddress();
  t += "\n";
  t += "设备: ";
  t += irDevCount();
  t += " / ";
  t += IR_DEV_MAX;
  t += "\n";
  int presetBrands = 0;
  for (int i = 0; i < irDevTypeCount(); i++) presetBrands += irPresetBrandCount((uint8_t)i);
  t += "码库: ";
  t += irPresetCount();
  t += " 组（品牌 ";
  t += presetBrands;
  t += " 个）/ 空调内置品牌 ";
  t += irAcTopBrandCount();
  t += " 个（含型号 ";
  t += irAcBrandCount();
  t += " 种）\n";
  t += "按键: ";
  t += irStoreCount();
  t += " / ";
  t += IR_BTN_MAX;
  t += "\n";
  t += "引脚: 发射 GPIO";
  t += PIN_IR_LED;
  t += " / 接收 GPIO";
  t += PIN_IR_RECV;
  t += "\n";
  t += "学码: ";
  t += irLearnActive() ? "等待信号" : (irLearnDone() ? "已收到一帧" : "空闲");
  t += "\n";
  t += "空闲堆: ";
  t += ESP.getFreeHeap() / 1024;
  t += " KB / 最低 ";
  t += ESP.getMinFreeHeap() / 1024;
  t += " KB\n";
  t += "系统时间: ";
  time_t now = time(nullptr);
  if (now < 1600000000) {
    t += "未对时（开机 ";
    t += millis() / 1000;
    t += " 秒）\n";
  } else {
    struct tm tmNow;
    localtime_r(&now, &tmNow);
    char buf[32];
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tmNow);
    t += buf;
    t += "\n";
  }

  // 家人免密分享链接：把这个地址发给家人，浏览器打开后会自动写 Cookie
  String base = siteBase();
  t += "免密链接: ";
  t += base;
  t += "/?k=";
  t += s_webToken;
  t += "\n";
  t += "换令牌: ";
  t += base;
  t += "/token?new=<新令牌>（需管理员密码）\n";
  t += "换密码: ";
  t += base;
  t += "/pass?new=<新密码>（需管理员密码）\n";

  s_server.send(200, "text/plain; charset=utf-8", t);
}

// 管理员设置页：改密码、换令牌、查看家人分享链接（仅 Basic Auth 管理员可进，Cookie 无效）
static void handleSettings() {
  if (!s_server.authenticate(WEB_AUTH_USER, s_webPass)) {
    s_server.requestAuthentication(BASIC_AUTH, "IR Remote");
    return;
  }

  String base = siteBase();
  String token = s_webToken;

  String body;
  body += F("<div class=\"card\"><div class=\"nm\">修改登录密码</div>");
  body += F("<div class=\"tag\">用户名固定为 admin。改完旧密码立即失效，浏览器会要求用新密码重新登录。</div>");
  body += F("<form method=\"POST\" action=\"/pass\" onsubmit=\"return ckpass(this)\">");
  body += F("<input type=\"password\" name=\"new\" placeholder=\"新密码（至少 8 位）\" required minlength=\"8\" autocomplete=\"new-password\">");
  body += F("<input type=\"password\" placeholder=\"再输一次确认\" required autocomplete=\"new-password\">");
  body += F("<button class=\"pri\">更新密码</button></form></div>");

  body += F("<div class=\"card\"><div class=\"nm\">免密令牌 / 家人分享</div>");
  body += F("<div class=\"tag\">家人点开下面链接一次即可免密登录一年（写 Cookie）。更换令牌后，旧链接和旧 Cookie 立即失效。</div>");
  body += F("<div class=\"tag\" style=\"word-break:break-all;line-height:1.6\">家人分享链接：<br><a href=\"");
  body += base;
  body += F("/?k=");
  body += esc(token.c_str());
  body += F("\">");
  body += base;
  body += F("/?k=");
  body += esc(token.c_str());
  body += F("</a></div>");
  body += F("<form method=\"POST\" action=\"/token\" style=\"margin-top:8px\">");
  body += F("<input type=\"text\" name=\"new\" value=\"");
  body += esc(token.c_str());
  body += F("\" required minlength=\"8\">");
  body += F("<button class=\"pri\">更新令牌</button></form></div>");

  body += F("<script>function ckpass(f){if(f.elements['new'].value!==f.elements[1].value){alert('两次输入的密码不一致');return false;}return true;}</script>");

  sendPage("设置", 4, "", body);
}

// ===== 入口 =====

void webBegin() {
  authBegin();

  s_server.on("/", HTTP_GET, handleDevices);
  s_server.on("/add", HTTP_GET, handleAdd);
  s_server.on("/dev", HTTP_GET, handleDevice);
  s_server.on("/dev/add", HTTP_POST, handleDevAdd);
  s_server.on("/dev/del", HTTP_POST, handleDevDel);
  s_server.on("/preset/test", HTTP_POST, handlePresetTest);
  s_server.on("/ac", HTTP_POST, handleAc);
  s_server.on("/send", HTTP_POST, handleSend);
  s_server.on("/del", HTTP_POST, handleDel);
  s_server.on("/learn", HTTP_GET, handleLearn);
  s_server.on("/learn/start", HTTP_POST, handleLearnStart);
  s_server.on("/learn/cancel", HTTP_POST, handleLearnCancel);
  s_server.on("/learn/save", HTTP_POST, handleLearnSave);
  s_server.on("/manual", HTTP_GET, handleManual);
  s_server.on("/manual/submit", HTTP_POST, handleManualSubmit);
  s_server.on("/gree", HTTP_POST, handleGree);
  s_server.on("/wifi", HTTP_GET, handleWifi);
  s_server.on("/wifi/state", HTTP_GET, handleWifiState);
  s_server.on("/wifi/scan", HTTP_GET, handleWifiScan);
  s_server.on("/wifi/save", HTTP_POST, handleWifiSave);
  s_server.on("/wifi/del", HTTP_POST, handleWifiDel);
  s_server.on("/status", HTTP_GET, handleStatus);
  s_server.on("/settings", HTTP_GET, handleSettings);
  // /token、/pass 同时接受 GET（手拼 URL）和 POST（设置页表单）
  s_server.on("/token", HTTP_ANY, handleToken);
  s_server.on("/pass", HTTP_ANY, handleChangePass);
  s_server.onNotFound([]() {
    // 配网热点期间，任意地址都跳到配置页，保证手机能弹出配网门户
    if (wifiMgrPortalActive()) {
      s_server.sendHeader("Location", "/wifi", true);
      s_server.send(302, "text/plain", "");
      return;
    }
    s_server.send(404, "text/plain; charset=utf-8", "页面不存在");
  });

  // 登记需要读取的请求头：此版本 WebServer 默认只收集显式登记的头，
  // 否则 header("Cookie") 与 header("X-Forwarded-Proto") 均返回空，
  // 会导致令牌 Cookie 免密失效、/status 分享链接缺域名。
  static const char* kHeaderKeys[] = {"Cookie", "X-Forwarded-Proto"};
  s_server.collectHeaders(kHeaderKeys, 2);

  s_server.begin();
  ESP_LOGI(TAG, "HTTP 服务已启动（端口 80，用户名 %s）", WEB_AUTH_USER);
}

void webHandle() { s_server.handleClient(); }
