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
#include "ir_codes.h"
#include "ir_learn.h"
#include "ir_store.h"
#include "web_ui.h"

static const char* TAG = "Web";

static WebServer s_server(80);
static Preferences s_prefs;
static char s_webPass[32] = WEB_PASS_DEFAULT;

// 单份按键缓冲，避免在栈上放一份 1.2KB 的 IrButton
static IrButton s_btn;
// 一次性提示信息，渲染后清空（单用户场景足够）
static String s_msg;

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

// nav：0=面板 1=学码 2=手动发码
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

  static const char* const kNavName[] = {"按键面板", "学码", "手动发码"};
  static const char* const kNavHref[] = {"/", "/learn", "/manual"};
  for (int i = 0; i < 3; i++) {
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
}

static bool requireAuth() {
  if (s_server.authenticate(WEB_AUTH_USER, s_webPass)) return true;
  s_server.requestAuthentication(BASIC_AUTH, "IR Remote");
  return false;
}

// ===== 按键面板 =====

static void handleRoot() {
  if (!requireAuth()) return;

  String body;
  body += F("<div class=\"tip\">已保存 ");
  body += irStoreCount();
  body += F(" / ");
  body += IR_BTN_MAX;
  body += F(" 个按键。点「发送」立即发射，发完板载灯会快闪。</div>");

  if (irStoreCount() == 0) {
    body += F("<div class=\"tip\">还没有按键：去「学码」录一个遥控器按键，或到「手动发码」用内置协议。</div>");
  } else {
    body += F("<div class=\"grid\">");
    for (int i = 0; i < irStoreCount(); i++) {
      if (!irStoreLoadMeta(i, &s_btn)) continue;
      body += F("<div class=\"card\"><div class=\"nm\">");
      body += esc(s_btn.name);
      body += F("</div><div class=\"tag\">");
      if (s_btn.kind == 1) {
        body += F("原始时序 ");
        body += s_btn.rawLen;
        body += F(" 点");
      } else {
        body += irProtoName(s_btn.proto);
        body += F(" ");
        body += s_btn.bits;
        body += F("bit");
      }
      body += F("</div><form method=\"POST\" action=\"/send\">");
      body += F("<input type=\"hidden\" name=\"i\" value=\"");
      body += i;
      body += F("\"><button class=\"pri\">发送</button></form>");
      body += F("<form method=\"POST\" action=\"/del\">");
      body += F("<input type=\"hidden\" name=\"i\" value=\"");
      body += i;
      body += F("\"><button class=\"del\">删除</button></form></div>");
    }
    body += F("</div>");
  }

  sendPage("按键面板", 0, "", body);
}

static void handleSend() {
  if (!requireAuth()) return;

  int i = s_server.arg("i").toInt();
  if (!irStoreLoad(i, &s_btn)) {
    s_msg = "按键不存在";
    redirect("/");
    return;
  }

  bool ok = (s_btn.kind == 1) ? irSendRawFrame(s_btn.raw, s_btn.rawLen, s_btn.freq)
                              : irSendProto(s_btn.proto, s_btn.code, s_btn.bits);
  s_msg = ok ? (String("已发送：") + s_btn.name) : (String("发送失败：") + s_btn.name);
  redirect("/");
}

static void handleDel() {
  if (!requireAuth()) return;

  int i = s_server.arg("i").toInt();
  s_msg = irStoreRemove(i) ? "已删除一个按键" : "删除失败：按键不存在";
  redirect("/");
}

// ===== 学码 =====

static void handleLearn() {
  if (!requireAuth()) return;

  const char* refresh = "";
  String body;

  if (irLearnActive()) {
    refresh = "<meta http-equiv=\"refresh\" content=\"1\">";
    body += F("<div class=\"card\"><div class=\"nm\">正在等待红外信号…</div>");
    body += F("<div class=\"tag\">把遥控器对准接收头，按下要学习的键。最多等 ");
    body += (unsigned long)(IR_LEARN_TIMEOUT_MS / 1000);
    body += F(" 秒，本页每秒自动刷新。</div>");
    body += F("<form method=\"POST\" action=\"/learn/cancel\"><button>取消</button></form></div>");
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
    body += F("<label>按键名称</label><input name=\"name\" maxlength=\"");
    body += IR_BTN_NAME_MAX;
    body += F("\" required placeholder=\"例如：客厅电视-电源\">");
    body += F("<div class=\"row\" style=\"margin-top:10px\">");
    if (r.decoded && irProtoIndexByType(r.proto) >= 0) {
      body += F("<button class=\"pri grow\" name=\"kind\" value=\"0\">存为协议编码</button>");
    }
    if (r.rawLen > 0) {
      body += F("<button class=\"pri grow\" name=\"kind\" value=\"1\">存为原始时序</button>");
    }
    body += F("</div></form>");
    body += F("<form method=\"POST\" action=\"/learn/start\" style=\"margin-top:8px\">");
    body += F("<button>重新学习</button></form></div>");
  } else {
    body += F("<div class=\"card\"><div class=\"nm\">学码</div>");
    body += F("<div class=\"tag\">点下面的按钮后，");
    body += (unsigned long)(IR_LEARN_TIMEOUT_MS / 1000);
    body += F(" 秒内用原遥控器对着接收头按一下要学习的键。");
    body += F("能识别协议的存成编码更省空间，识别不了的按原始时序原样重放。</div>");
    body += F("<form method=\"POST\" action=\"/learn/start\">");
    body += F("<button class=\"pri\">开始学习</button></form></div>");
  }

  sendPage("学码", 1, refresh, body);
}

static void handleLearnStart() {
  if (!requireAuth()) return;
  irLearnStart();
  redirect("/learn");
}

static void handleLearnCancel() {
  if (!requireAuth()) return;
  irLearnCancel();
  redirect("/learn");
}

static void handleLearnSave() {
  if (!requireAuth()) return;

  if (!irLearnDone()) {
    s_msg = "没有可保存的学习结果";
    redirect("/learn");
    return;
  }

  String name = s_server.arg("name");
  name.trim();
  if (name.isEmpty()) {
    s_msg = "按键名称不能为空";
    redirect("/learn");
    return;
  }

  const IrLearnResult& r = irLearnResult();
  int kind = s_server.arg("kind").toInt();

  memset(&s_btn, 0, sizeof(s_btn));
  strlcpy(s_btn.name, name.c_str(), sizeof(s_btn.name));
  s_btn.freq = r.freq;

  if (kind == 0) {
    int idx = irProtoIndexByType(r.proto);
    if (!r.decoded || idx < 0) {
      s_msg = "该协议不在内置码库，无法按编码保存";
      redirect("/learn");
      return;
    }
    s_btn.kind = 0;
    s_btn.proto = (uint8_t)idx;
    s_btn.code = r.code;
    s_btn.bits = r.bits;
  } else {
    if (r.rawLen == 0) {
      s_msg = "没有原始时序可保存";
      redirect("/learn");
      return;
    }
    s_btn.kind = 1;
    s_btn.rawLen = r.rawLen;
    memcpy(s_btn.raw, r.raw, (size_t)r.rawLen * sizeof(uint16_t));
  }

  if (irStoreAdd(&s_btn)) {
    s_msg = String("已保存：") + name;
  } else {
    s_msg = String("保存失败（可能已达上限 ") + IR_BTN_MAX + " 个）";
  }
  redirect("/");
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

  redirect("/manual");
}

static void handleGree() {
  if (!requireAuth()) return;

  bool on = s_server.arg("on") == "1";
  irSendGreeAc(on, GREE_TARGET_TEMP);
  s_msg = on ? "已发送格力空调开机" : "已发送格力空调关机";
  redirect("/manual");
}

// ===== 状态 =====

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
  }
  t += "MAC: ";
  t += WiFi.macAddress();
  t += "\n";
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

  s_server.send(200, "text/plain; charset=utf-8", t);
}

// ===== 入口 =====

void webBegin() {
  authBegin();

  s_server.on("/", HTTP_GET, handleRoot);
  s_server.on("/send", HTTP_POST, handleSend);
  s_server.on("/del", HTTP_POST, handleDel);
  s_server.on("/learn", HTTP_GET, handleLearn);
  s_server.on("/learn/start", HTTP_POST, handleLearnStart);
  s_server.on("/learn/cancel", HTTP_POST, handleLearnCancel);
  s_server.on("/learn/save", HTTP_POST, handleLearnSave);
  s_server.on("/manual", HTTP_GET, handleManual);
  s_server.on("/manual/submit", HTTP_POST, handleManualSubmit);
  s_server.on("/gree", HTTP_POST, handleGree);
  s_server.on("/status", HTTP_GET, handleStatus);
  s_server.onNotFound([]() {
    s_server.send(404, "text/plain; charset=utf-8", "页面不存在");
  });

  s_server.begin();
  ESP_LOGI(TAG, "HTTP 服务已启动（端口 80，用户名 %s）", WEB_AUTH_USER);
}

void webHandle() { s_server.handleClient(); }
