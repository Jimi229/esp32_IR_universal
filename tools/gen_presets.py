#!/usr/bin/env python3
r"""从公开红外码库抽取各类电器码组，生成 src/ir_presets_data.h。

按 Flipper-IRDB 的分类目录分别抽电视 / 机顶盒 / 盒子 / 投影仪 / 功放 / DVD / 净化器 / 相机 /
风扇 / 灯的码组，每组带设备类型（IR_DEV_TYPE_*）和品牌，网页上按「类型 → 品牌 → 码组」挑选。

数据来源（两个仓库都用 blob:none + no-checkout 浅克隆，脚本只用 git ls-tree / git show 按需取 blob，
不走 GitHub API，避免 403 限流）：

  1) irdb  https://github.com/probonopd/irdb
     git clone --filter=blob:none --no-checkout --depth 1 https://github.com/probonopd/irdb.git %TEMP%\irdb_src
     许可：不是 public domain。见仓库 LICENSE.md —— 允许随产品分发/访问，但要求先开 issue 报备，
     并在产品里保留「Contains/accesses irdb by Simon Peter and contributors, used under permission.」署名。

  2) Flipper-IRDB  https://github.com/logickworkshop/Flipper-IRDB
     git clone --filter=blob:none --no-checkout --depth 1 https://github.com/logickworkshop/Flipper-IRDB.git %TEMP%\flipper_ir
     许可：CC0 1.0 Universal（见仓库 LICENSE）。

只收录能落到固件内置协议的三种：NEC 系（NEC / NEC1 / NECx1 / NECx2 / NECext）、SAMSUNG（Samsung32）、
SONY（Sony12/15/20、SIRC/SIRC15/SIRC20）。其它协议整行跳过。

码值位序：IRremoteESP8266 的 sendNEC / sendSAMSUNG / sendSony 内部都用 sendGeneric(..., MSBfirst=true)
串行移位发送，而这三种协议在线路上是 LSB first，所以库要求传入「反序后的 raw 值」（见 ir_NEC.cpp
encodeNEC、ir_Samsung.cpp encodeSAMSUNG 都对每个字节做了 reverseBits，ir_Sony.cpp encodeSony 对整个
nbits 做 reverseBits）。本脚本按同样规则把码库里的逻辑值换算成 raw 值，与固件学习到的按键（r.value）一致。

用法：
  python tools/gen_presets.py
  python tools/gen_presets.py --irdb D:\\temp\\irdb_src --flipper D:\\temp\\flipper_ir
  python tools/gen_presets.py --no-flipper          # 只用 irdb
"""

import argparse
import hashlib
import os
import re
import subprocess
import sys
import tempfile
import time

OUT_DEFAULT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src",
                           "ir_presets_data.h")

# 设备类型编号必须与 src/ir_dev.h 的 IR_DEV_TYPE_* 完全一致
TV, AC, FAN, LIGHT, CUSTOM = 0, 1, 2, 3, 4
STB, BOX, PROJ, AMP, DVD, HEATER, AIR, CAM = 5, 6, 7, 8, 9, 10, 11, 12

TYPE_NAMES = {
    TV: "IR_DEV_TYPE_TV", AC: "IR_DEV_TYPE_AC", FAN: "IR_DEV_TYPE_FAN",
    LIGHT: "IR_DEV_TYPE_LIGHT", CUSTOM: "IR_DEV_TYPE_CUSTOM", STB: "IR_DEV_TYPE_STB",
    BOX: "IR_DEV_TYPE_BOX", PROJ: "IR_DEV_TYPE_PROJ", AMP: "IR_DEV_TYPE_AMP",
    DVD: "IR_DEV_TYPE_DVD", HEATER: "IR_DEV_TYPE_HEATER", AIR: "IR_DEV_TYPE_AIR",
    CAM: "IR_DEV_TYPE_CAM",
}

# 总共最多几组码（flash 里每键约 30 字节，别无限收）
MAX_TOTAL_SETS = 90

# ===== 键位映射 =====
# slot 取自 src/ir_dev.cpp 的 kTvSlots。先做归一化（小写；_ - / 空格统一成 _），再查表；
# Android 风格的 KEY_ 前缀会去掉再查一次；带正负号的（VOLUME +、Ch_next 之外）按符号判方向。
SLOT_MAP = {
    # 电源
    "power": "pwr", "power_toggle": "pwr", "power_on_off": "pwr", "power_on": "pwr",
    "power_off": "pwr", "toggle_power": "pwr", "pow": "pwr", "pwr": "pwr",
    "mute": "mute",
    # 音量
    "volume_up": "volp", "vol_up": "volp", "volume_plus": "volp", "volumeup": "volp",
    "volup": "volp", "louder": "volp",
    "volume_down": "volm", "vol_down": "volm", "volume_minus": "volm", "vol_dn": "volm",
    "volumedown": "volm", "voldown": "volm", "quieter": "volm",
    # 频道
    "channel_up": "chp", "ch_up": "chp", "ch_next": "chp", "ch_plus": "chp",
    "channelup": "chp", "chup": "chp", "chnext": "chp", "next_channel": "chp",
    "prog_up": "chp", "program_up": "chp",
    "channel_down": "chm", "ch_down": "chm", "ch_prev": "chm", "ch_minus": "chm",
    "channeldown": "chm", "chdown": "chm", "chprev": "chm", "prev_channel": "chm",
    "prog_down": "chm", "program_down": "chm",
    # 信号源 / 菜单
    "input_source": "src", "source": "src", "input": "src", "tv_video": "src",
    "tv_av": "src", "av": "src", "signal_source": "src", "external_input": "src",
    "menu": "menu", "settings": "menu", "main_menu": "menu",
    # 方向 / 确定
    "cursor_up": "up", "up": "up", "arrow_up": "up", "up_arrow": "up",
    "cursor_down": "dn", "down": "dn", "arrow_down": "dn", "down_arrow": "dn",
    "cursor_left": "lt", "left": "lt", "arrow_left": "lt", "left_arrow": "lt",
    "cursor_right": "rt", "right": "rt", "arrow_right": "rt", "right_arrow": "rt",
    "enter": "ok", "ok": "ok", "select": "ok", "cursor_enter": "ok",
    # 主页 / 返回
    "return": "back", "exit": "back", "back": "back", "return_exit": "back",
    "go_back": "back",
    "home": "home", "smart_hub": "home", "smart_home": "home",
    # 播放控制（功放 / DVD）
    "play": "play", "play_pause": "play", "playpause": "play", "pause": "play",
    "pause_play": "play", "pause_playback": "play", "playback": "play", "review": "play",
    "stop": "stop", "stop_playback": "stop",
    "next": "next", "next_track": "next", "skip_forward": "next", "track_up": "next",
    "previous": "prev", "prev": "prev", "prev_track": "prev", "skip_back": "prev",
    "track_down": "prev", "previous_track": "prev",
    "rewind": "rew", "rew": "rew", "fast_rewind": "rew", "search_back": "rew",
    "fast_forward": "fwd", "ff": "fwd", "ffwd": "fwd", "search_forward": "fwd",
    "eject": "eject", "open_close": "eject", "open": "eject", "close": "eject",
    # 风扇 / 净化器
    "fan_speed": "spd", "speed": "spd", "fan": "spd", "wind_speed": "spd",
    "swing": "swing", "oscillate": "swing", "oscillation": "swing",
    "natural": "nat", "natural_wind": "nat", "natural_wind_mode": "nat",
    "sleep": "night", "sleep_mode": "night", "night": "night", "night_light": "night",
    "light": "light", "display": "light", "led": "light", "lamp": "light",
    "timer": "timer", "sleep_timer": "timer",
    # 灯
    "brightness_up": "bup", "brighter": "bup", "bright_up": "bup",
    "brightness_plus": "bup",
    "brightness_down": "bdn", "dimmer": "bdn", "bright_down": "bdn",
    "brightness_minus": "bdn",
    "warm": "warm", "warm_light": "warm", "warm_white": "warm",
    "cool": "cool", "cool_light": "cool", "cool_white": "cool",
    # 相机
    "shutter": "shut", "shoot": "shut", "capture": "shut", "take_photo": "shut",
    "zoom_in": "zfwd", "zoom_out": "zbck", "zoom_plus": "zfwd", "zoom_minus": "zbck",
    "delete": "del", "erase": "del", "del": "del",
}

# 各类型面板上实际存在的键位 id（与 src/ir_dev.cpp 的布局表一致）；
# 映射到面板上没有的键位会变成「隐形键」，这里直接降级成额外按键。
TV_SLOTS = {"pwr", "mute", "src", "menu", "up", "lt", "ok", "rt", "dn", "home", "back",
            "volp", "chp", "volm", "chm",
            "1", "2", "3", "4", "5", "6", "7", "8", "9", "0"}
SLOTS_BY_TYPE = {
    TV: TV_SLOTS, STB: TV_SLOTS, BOX: TV_SLOTS,
    PROJ: {"pwr", "mute", "src", "menu", "up", "lt", "ok", "rt", "dn", "back", "home",
           "volm", "volp"},
    AMP: {"pwr", "eject", "up", "lt", "ok", "rt", "dn", "menu", "back", "rew", "play",
          "fwd", "prev", "stop", "next", "volm", "mute", "volp", "src", "home"},
    FAN: {"pwr", "timer", "spd", "swing", "mode", "nat"},
    LIGHT: {"pwr", "night", "bup", "bdn", "warm", "cool"},
    AIR: {"pwr", "timer", "spd", "mode", "night", "light"},
    CAM: {"pwr", "mode", "up", "lt", "ok", "rt", "dn", "shut", "play", "zfwd", "zbck",
          "menu", "del"},
}
SLOTS_BY_TYPE[DVD] = SLOTS_BY_TYPE[AMP]

# irdb 品牌目录 → 显示名（按品牌顺序扫描；命中不了内置协议的码组自然被过滤）
IRDB_BRANDS = [
    ("Samsung", "三星"), ("LG", "LG"), ("Sony", "索尼"), ("Toshiba", "东芝"),
    ("Hitachi", "日立"), ("Sanyo", "三洋"), ("AOC", "AOC"), ("Grundig", "根德"),
    ("Thomson", "汤姆逊"), ("TCL", "TCL"), ("Konka", "康佳"), ("Sharp", "夏普"),
    ("Philips", "飞利浦"), ("Panasonic", "松下"),
]

# Flipper-IRDB 的 TV 品牌目录 → 显示名（国产优先，其次常见国际品牌）
FLIPPER_TV_BRANDS = [
    ("Xiaomi", "小米"), ("Hisense", "海信"), ("Skyworth", "创维"), ("TCL", "TCL"),
    ("Konka", "康佳"), ("Changhong", "长虹"), ("Haier", "海尔"), ("Coocaa", "酷开"),
    ("LeTV", "乐视"), ("Samsung", "三星"), ("LG", "LG"), ("Sony", "索尼"),
    ("Philips", "飞利浦"), ("Sharp", "夏普"), ("Toshiba", "东芝"),
    ("Panasonic", "松下"), ("Hitachi", "日立"), ("JVC", "JVC"),
    ("Grundig", "根德"), ("Thomson", "汤姆逊"), ("Sanyo", "三洋"),
]

# Flipper-IRDB 分类目录配置：
# （目录, 设备类型, 品牌上限, 每品牌最多码组, 每组至少命中键位数, 品牌显示名表）
# 显示名表里没有的品牌直接用目录名。品牌上限是为了控制 flash 体积和编译时间。
FLIPPER_CATEGORIES = [
    ("TVs", TV, 21, 3, 12, dict(FLIPPER_TV_BRANDS)),
    ("Cable_Boxes", STB, 8, 2, 8, {}),
    ("Streaming_Devices", BOX, 8, 2, 8, {}),
    ("Projectors", PROJ, 8, 2, 7, {}),
    ("Audio_and_Video_Receivers", AMP, 8, 2, 7, {}),
    ("DVD_Players", DVD, 8, 2, 8, {}),
    ("Air_Purifiers", AIR, 6, 2, 4, {}),
    ("Cameras", CAM, 5, 2, 6, {}),
    ("Fans", FAN, 6, 2, 4, {}),
    ("LED_Lighting", LIGHT, 4, 2, 3, {}),
]

# 扫描时跳过的非品牌目录
SKIP_DIRS = {"BrandUnknown", "Unknown", "_Converted_", "Unbranded", "Miscellaneous"}

# 输出时的品牌顺序：国产在前，其余按发现顺序补在后面
BRAND_ORDER = [
    "小米", "海信", "创维", "TCL", "康佳", "长虹", "海尔", "酷开", "乐视",
    "三星", "LG", "索尼", "飞利浦", "夏普", "东芝", "松下", "日立", "三洋",
    "AOC", "根德", "汤姆逊", "JVC",
]

# irdb 里算作电视的机型目录；品牌下没有这些目录时退回 Unknown_* 目录
TV_DIRS = ("TV", "LCD TV", "LCD", "LED TV", "Plasma", "HDTV", "Television")

# 单个品牌最多读多少个码表文件（git show 是逐 blob 拉取，读太多很慢）
MAX_FILES_PER_BRAND = 40
# 连续这么多个文件读不下来就当网络问题，先跳过该品牌（重跑会接着用本地缓存）
MAX_FETCH_FAILS = 6


# ===== git 访问 =====
# 走 partial clone 的 blob 是按需联网拉的，网络不好时会卡很久，所以限制低速超时并重试；
# 拉下来的 blob 缓存到本地目录，重跑脚本不会再联网（同一 commit 内内容不变）。
GIT_ENV = dict(os.environ, GIT_TERMINAL_PROMPT="0",
               GIT_HTTP_LOW_SPEED_LIMIT="1000", GIT_HTTP_LOW_SPEED_TIME="15")

CACHE_DIR = None
_HEAD_CACHE = {}


def git(repo, *args):
    p = subprocess.run(["git", "-C", repo] + list(args), capture_output=True, env=GIT_ENV)
    if p.returncode != 0:
        raise RuntimeError("git %s 失败：%s" % (" ".join(args),
                                               p.stderr.decode("utf-8", "replace").strip()))
    return p.stdout.decode("utf-8", "replace")


def head_commit(repo):
    if repo not in _HEAD_CACHE:
        _HEAD_CACHE[repo] = git(repo, "rev-parse", "HEAD").strip()
    return _HEAD_CACHE[repo]


def ls_paths(repo, prefix):
    out = git(repo, "ls-tree", "-r", "--name-only", "HEAD", prefix + "/")
    return [p for p in out.splitlines() if p]


def show(repo, path, tries=2):
    cache_file = None
    if CACHE_DIR:
        key = hashlib.md5(("%s|%s|%s" % (repo, head_commit(repo), path)).encode()).hexdigest()
        cache_file = os.path.join(CACHE_DIR, key)
        if os.path.exists(cache_file):
            with open(cache_file, encoding="utf-8", errors="replace") as f:
                return f.read()

    for i in range(tries):
        try:
            text = git(repo, "show", "HEAD:" + path)
            break
        except RuntimeError:
            if i == tries - 1:
                raise
            time.sleep(5)

    if cache_file:
        os.makedirs(CACHE_DIR, exist_ok=True)
        with open(cache_file, "w", encoding="utf-8", newline="") as f:
            f.write(text)
    return text


# ===== 位序换算 =====
def rev(value, nbits):
    r = 0
    for i in range(nbits):
        r = (r << 1) | ((value >> i) & 1)
    return r


def rev32_per_byte(value):
    """NEC / SAMSUNG：库对每个字节单独 reverseBits（见 encodeNEC / encodeSAMSUNG）。"""
    return (rev(value >> 24 & 0xFF, 8) << 24 | rev(value >> 16 & 0xFF, 8) << 16 |
            rev(value >> 8 & 0xFF, 8) << 8 | rev(value & 0xFF, 8))


def nec_frame(lo, hi, func):
    """NEC 普通帧：地址 + 地址反码 + 命令 + 命令反码（逻辑顺序），再换成库要的 raw。"""
    lo &= 0xFF
    logical = (lo << 24) | ((hi & 0xFF) << 16) | ((func & 0xFF) << 8) | ((~func) & 0xFF)
    return rev32_per_byte(logical)


def nec_ext_frame(addr16, func):
    """NEC 扩展帧：16 位地址 + 命令 + 命令反码。

    扩展帧的地址是 16 位整数按低字节先发，encodeNEC 里用的是 reverseBits(address, 16)，
    等价于「低字节反序放前、高字节反序放后」，不能简单按大端字节序逐字节反序。
    """
    lo = addr16 & 0xFF
    hi = (addr16 >> 8) & 0xFF
    return (rev(lo, 8) << 24 | rev(hi, 8) << 16 |
            rev(func & 0xFF, 8) << 8 | rev((~func) & 0xFF, 8))


def sony_frame(dev, cmd, nbits):
    """SIRC：低位起是命令 7 位 + 设备位，库要整字反序后传入。"""
    logical = ((dev << 7) | (cmd & 0x7F)) & ((1 << nbits) - 1)
    return rev(logical, nbits)


# ===== 键名归一化 =====
def norm(text):
    s = text.strip().strip('"').strip("'")
    s = re.sub(r"[_\-/\s]+", "_", s.lower())
    return s.strip("_")


def lookup_slot(name):
    raw = name.strip().strip('"').strip("'").rstrip()
    sign = ""
    if raw.endswith("+") or raw.endswith("-"):
        sign = raw[-1]
        raw = raw[:-1]
    n = norm(raw)
    cands = [n]
    if n.startswith("key_"):
        cands.append(n[4:])
    for c in cands:
        if c in SLOT_MAP:
            return SLOT_MAP[c]
        if re.fullmatch(r"\d", c):
            return c
        if sign and c in ("volume", "vol"):
            return "volp" if sign == "+" else "volm"
        if sign and c in ("channel", "ch", "program", "prog"):
            return "chp" if sign == "+" else "chm"
    return ""


def clean_name(name):
    s = name.replace('"', "").replace("\\", "/").strip()
    return s or "KEY"


def build_set(rows, allowed):
    """rows = [(name, protoType, bits, code)] → (keys, 命中键位数)。

    allowed 是该设备类型面板上存在的键位 id；映射到面板以外的键位会变成
    「隐形键」（页面上既不在面板里也不在「其他按键」里），所以一律降级成额外按键。
    同一个键位只留第一个命中的码，后面的也降级成额外按键；
    额外按键的 name 去重，重复加 _2/_3 后缀。
    """
    keys = []
    used = set()
    seen_names = set()
    for name, proto_type, bits, code in rows:
        slot = lookup_slot(name)
        if slot and slot not in allowed:
            slot = ""
        if slot and slot in used:
            slot = ""
        if slot:
            used.add(slot)

        nm = clean_name(name)
        low = nm.lower()
        if slot == "":
            base = nm
            k = 2
            while low in seen_names:
                nm = "%s_%d" % (base, k)
                low = nm.lower()
                k += 1
        elif low in seen_names:
            continue  # 键位已占用且名字重复，直接丢掉
        seen_names.add(low)
        keys.append((nm, slot, proto_type, bits, code))
    return keys, len(used)


def set_signature(keys):
    """用于同品牌内查重：只比实际绑到键位上的码。"""
    return tuple(sorted((k[1], k[2], k[3], k[4]) for k in keys if k[1]))


# ===== irdb =====
IRDB_NEC = {"NEC", "NEC1", "NECX1", "NECX2"}
IRDB_SONY = {"SONY12": (12, 5), "SONY15": (15, 8), "SONY20": (20, 13)}


def irdb_row(name, proto, dev, sub, func):
    p = proto.upper()
    if p in IRDB_NEC:
        # irdb 的 subdevice 为 -1 时是「地址反码」写法
        sub = sub if sub >= 0 else (~dev) & 0xFF
        return ("NEC", 32, nec_frame(dev, sub, func))
    if p in IRDB_SONY:
        nbits, devbits = IRDB_SONY[p]
        if nbits == 20:
            # Sony20：device 是 5 位设备号，subdevice 是 8 位扩展位，拼成 13 位后扩展位在高
            dev13 = dev & 0x1F
            if sub >= 0:
                dev13 |= (sub & 0xFF) << 5
        else:
            dev13 = dev & ((1 << devbits) - 1)
        return ("SONY", nbits, sony_frame(dev13, func, nbits))
    return None


def irdb_parse(text):
    rows = []
    for line in text.splitlines():
        parts = [p.strip() for p in line.split(",")]
        if len(parts) < 5 or parts[0].lower() == "functionname":
            continue
        try:
            dev, sub, func = int(parts[2]), int(parts[3]), int(parts[4])
        except ValueError:
            continue
        enc = irdb_row(parts[0], parts[1], dev, sub, func)
        if enc is not None:
            rows.append((parts[0],) + enc)
    return rows


def irdb_candidates(paths, brand):
    """挑出该品牌下属于电视的码表文件。"""
    tv, unknown = [], []
    for p in paths:
        if not p.lower().endswith(".csv"):
            continue
        parts = p.split("/")
        dirs = parts[2:-1]  # codes/<brand>/<机型目录>/<文件>.csv
        if any(d in TV_DIRS for d in dirs):
            tv.append(p)
        elif any(d.startswith("Unknown_") for d in dirs):
            unknown.append(p)
    return sorted(tv) or sorted(unknown)


def scan_irdb(repo, brand, display, out, sigs, max_sets, min_slots):
    try:
        paths = ls_paths(repo, "codes/" + brand)
    except RuntimeError as e:
        print("  跳过 irdb/%s：%s" % (brand, e), file=sys.stderr)
        return
    cands = irdb_candidates(paths, brand)
    if not cands:
        print("  跳过 irdb/%s：没有电视码表目录" % brand, file=sys.stderr)
        return

    fails = 0
    for path in cands[:MAX_FILES_PER_BRAND]:
        if len(out) >= max_sets:
            break
        try:
            rows = irdb_parse(show(repo, path))
            fails = 0
        except RuntimeError as e:
            fails += 1
            print("  ! 读取失败 %s：%s" % (path, e), file=sys.stderr)
            if fails >= MAX_FETCH_FAILS:
                print("  ! irdb/%s 连续读取失败，跳过该品牌（网络问题，可重跑）" % brand,
                      file=sys.stderr)
                break
            continue
        keys, slots = build_set(rows, SLOTS_BY_TYPE[TV])
        if slots < min_slots:
            continue
        sig = set_signature(keys)
        if sig in sigs:
            continue
        sigs.add(sig)
        src = path.split("/", 2)[2][:-4]  # 机型目录/文件名，如 "TV/7,7"
        out.append({"brand": display, "label": "第%d组" % (len(out) + 1),
                    "origin": "irdb %s/%s" % (brand, src), "keys": keys})


# ===== Flipper-IRDB =====
FLIPPER_NEC = {"NEC", "NECEXT"}
FLIPPER_SONY = {"SIRC": (12, 0x1F), "SIRC15": (15, 0xFF), "SIRC20": (20, 0x1FFF)}


def flipper_row(proto, addr, cmd):
    p = proto.upper()
    if p == "SAMSUNG32":
        # 三星不是「地址 + 地址反码」而是「地址重复两遍 + 命令 + 命令反码」，
        # 见 ir_Samsung.cpp encodeSAMSUNG / decodeSAMSUNG 的说明
        a = addr & 0xFF
        c = cmd & 0xFF
        logical = (a << 24) | (a << 16) | (c << 8) | ((~c) & 0xFF)
        return ("SAMSUNG", 32, rev32_per_byte(logical))
    if p in FLIPPER_NEC:
        if p == "NECEXT":
            return ("NEC", 32, nec_ext_frame(addr & 0xFFFF, cmd))
        a = addr & 0xFF
        return ("NEC", 32, nec_frame(a, (~a) & 0xFF, cmd))
    if p in FLIPPER_SONY:
        nbits, mask = FLIPPER_SONY[p]
        return ("SONY", nbits, sony_frame(addr & mask, cmd, nbits))
    return None


def le32(text):
    """address / command 是 4 字节小端十六进制，如 '04 00 00 00' → 0x00000004。"""
    total = 0
    for i, part in enumerate(text.split()):
        total |= int(part, 16) << (8 * i)
    return total


def flipper_parse(text):
    rows = []
    rec = {}

    def flush():
        if not rec:
            return
        if rec.get("type", "").lower() != "parsed":
            return  # raw 条目没法还原成协议帧，跳过
        try:
            addr = le32(rec["address"])
            cmd = le32(rec["command"])
        except (KeyError, ValueError):
            return
        enc = flipper_row(rec.get("protocol", ""), addr, cmd)
        if enc is not None:
            rows.append((rec.get("name", ""),) + enc)

    for line in text.splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            if rec:
                flush()
                rec = {}
            continue
        key, sep, val = line.partition(":")
        if not sep:
            continue
        key = key.strip().lower()
        if key == "name" and rec:
            flush()
            rec = {}
        rec[key] = val.strip()
    flush()
    return rows


def ls_dirs(repo, prefix):
    """列出某个目录下的直接子目录名（-d 只列目录，输出形如 TVs/Hisense）。"""
    out = git(repo, "ls-tree", "-d", "--name-only", "HEAD", prefix + "/")
    return [p.rstrip("/").split("/")[-1] for p in out.splitlines() if p.strip()]


def scan_flipper(repo, category, dtype, brand, display, out, sigs, max_sets, min_slots):
    try:
        paths = ls_paths(repo, category + "/" + brand)
    except RuntimeError:
        print("  跳过 Flipper/%s/%s：仓库里没有这个目录" % (category, brand), file=sys.stderr)
        return
    files = sorted(p for p in paths if p.lower().endswith(".ir"))
    if not files:
        return

    fails = 0
    # 电视读得多一点（国产码表在目录深处），其它分类限制读取文件数，避免联网拉太久
    max_files = MAX_FILES_PER_BRAND if dtype == TV else 12
    for path in files[:max_files]:
        if len(out) >= max_sets:
            break
        try:
            rows = flipper_parse(show(repo, path))
            fails = 0
        except RuntimeError as e:
            fails += 1
            print("  ! 读取失败 %s：%s" % (path, e), file=sys.stderr)
            if fails >= MAX_FETCH_FAILS:
                print("  ! Flipper/%s/%s 连续读取失败，跳过该品牌（网络问题，可重跑）" %
                      (category, brand), file=sys.stderr)
                break
            continue
        keys, slots = build_set(rows, SLOTS_BY_TYPE[dtype])
        if slots < min_slots:
            continue
        sig = set_signature(keys)
        if sig in sigs:
            continue
        sigs.add(sig)
        out.append({"brand": display, "label": "第%d组" % (len(out) + 1),
                    "origin": "Flipper %s/%s/%s" % (category, brand, path.split("/")[-1][:-3]),
                    "keys": keys})


# ===== 输出 =====
def cstr(text):
    return '"%s"' % text.replace("\\", "\\\\").replace('"', '\\"')


def write_header(sets, path):
    lines = [
        "// 自动生成，不要手改。生成脚本：tools/gen_presets.py",
        "// 数据来源：",
        "//   irdb         https://github.com/probonopd/irdb（见其 LICENSE.md，需在产品中保留署名）",
        "//   Flipper-IRDB https://github.com/logickworkshop/Flipper-IRDB（CC0 1.0）",
        "// 只收录 NEC 系 / SAMSUNG / SONY(SIRC) 三种协议；code 已按 IRremoteESP8266",
        "// sendNEC / sendSAMSUNG / sendSony 需要的位序换算成 raw 值（与学习到的按键同格式）。",
        "#pragma once",
        "",
        "#include <IRremoteESP8266.h>",
        "",
        '#include "ir_dev.h"',
        '#include "ir_presets.h"',
        "",
    ]
    for idx, s in enumerate(sets):
        lines.append("// %s %s（%s）" % (s["brand"], s["label"], s["origin"]))
        lines.append("static const IrPresetKey kSet%dKeys[] = {" % idx)
        for name, slot, proto, bits, code in s["keys"]:
            lines.append("    {%s, %s, %s, %d, 0x%0*X}," %
                         (cstr(name), cstr(slot), proto, bits, (bits + 3) // 4, code))
        lines.append("};")
        lines.append("")

    lines.append("static const IrPresetSet kPresetSets[] = {")
    for idx, s in enumerate(sets):
        lines.append("    {%s, %s, %d, kSet%dKeys, %s}," %
                     (cstr(s["brand"]), cstr(s["label"]), len(s["keys"]), idx,
                      TYPE_NAMES[s["type"]]))
    lines.append("};")
    lines.append("")

    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines))

    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines))


def main():
    ap = argparse.ArgumentParser(description="从 irdb / Flipper-IRDB 生成 ir_presets_data.h")
    ap.add_argument("--irdb", default=os.path.join(tempfile.gettempdir(), "irdb_src"))
    ap.add_argument("--flipper", default=os.path.join(tempfile.gettempdir(), "flipper_ir"))
    ap.add_argument("--no-flipper", action="store_true", help="只用 irdb")
    ap.add_argument("--out", default=os.path.normpath(OUT_DEFAULT))
    ap.add_argument("--cache", default=os.path.join(tempfile.gettempdir(), "ir_presets_cache"),
                    help="已拉取 blob 的本地缓存目录，避免每次重跑都联网")
    ap.add_argument("--no-cache", action="store_true", help="不读写 blob 缓存")
    args = ap.parse_args()

    global CACHE_DIR
    CACHE_DIR = None if args.no_cache else args.cache

    by_key = {}   # (设备类型, 显示名) → 码组列表
    sigs = {}     # (设备类型, 显示名) → 已收码组的内容签名集合

    def bucket(dtype, display):
        k = (dtype, display)
        if k not in by_key:
            by_key[k] = []
            sigs[k] = set()
        return by_key[k], sigs[k]

    if os.path.isdir(os.path.join(args.irdb, ".git")):
        print("irdb: %s" % args.irdb)
        for name, display in IRDB_BRANDS:
            out, sig = bucket(TV, display)
            scan_irdb(args.irdb, name, display, out, sig, 3, 12)
    else:
        print("没有 irdb 仓库，跳过：%s" % args.irdb, file=sys.stderr)

    if not args.no_flipper:
        if os.path.isdir(os.path.join(args.flipper, ".git")):
            print("Flipper-IRDB: %s" % args.flipper)
            for cat, dtype, brand_max, per_brand, min_slots, names in FLIPPER_CATEGORIES:
                if names:
                    # 电视：固定品牌顺序（国产优先）
                    brands = [(b, names.get(b, b)) for b, _ in FLIPPER_TV_BRANDS]
                else:
                    # 其它分类：目录里的品牌直接枚举，按字母序截断
                    try:
                        dirs = sorted(d for d in ls_dirs(args.flipper, cat)
                                      if d not in SKIP_DIRS)
                    except RuntimeError as e:
                        print("  跳过分类 %s：%s" % (cat, e), file=sys.stderr)
                        continue
                    brands = [(d, d.replace("_", " ")) for d in dirs]
                for name, display in brands[:brand_max]:
                    out, sig = bucket(dtype, display)
                    scan_flipper(args.flipper, cat, dtype, name, display, out, sig,
                                 per_brand, min_slots)
        else:
            print("没有 Flipper-IRDB 仓库，只用 irdb：%s" % args.flipper, file=sys.stderr)

    # 输出顺序：类型从小到大；电视按 BRAND_ORDER，其余按品牌名排序
    ordered = []
    for dtype in sorted({t for t, _ in by_key}):
        names = [d for (t, d) in by_key if t == dtype]
        if dtype == TV:
            group = [b for b in BRAND_ORDER if b in names]
            group += [b for b in names if b not in group]
        else:
            group = sorted(names)
        ordered.extend((dtype, d) for d in group)

    sets = []
    for dtype, display in ordered:
        group = by_key[(dtype, display)]
        if not group:
            continue
        if len(sets) >= MAX_TOTAL_SETS:
            print("已达总码组上限 %d，后续品牌截断" % MAX_TOTAL_SETS, file=sys.stderr)
            break
        for s in group[:MAX_TOTAL_SETS - len(sets)]:
            s["type"] = dtype
            sets.append(s)

    if not sets:
        print("没有可用码组，放弃写入", file=sys.stderr)
        return 1

    print("\n品牌汇总：")
    print("  %-10s %-10s %-6s %s" % ("类型", "品牌", "码组", "每组键位/命中"))
    for dtype, display in ordered:
        group = [s for s in sets if s["type"] == dtype and s["brand"] == display]
        if not group:
            continue
        detail = ", ".join("%d/%d" % (len(s["keys"]),
                                      sum(1 for k in s["keys"] if k[1])) for s in group)
        print("  %-10d %-10s %-6d %s" % (dtype, display, len(group), detail))

    write_header(sets, args.out)
    print("\n共 %d 组码、%d 个类型、%d 个品牌，%d 个按键，已写入 %s" %
          (len(sets), len({s["type"] for s in sets}),
           len({(s["type"], s["brand"]) for s in sets}),
           sum(len(s["keys"]) for s in sets), os.path.abspath(args.out)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
