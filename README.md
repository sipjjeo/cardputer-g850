# 🕹️ SHARP PC-G850 模拟器 · Cardputer ADV / Cardputer Zero 双平台

![PlatformIO](https://img.shields.io/badge/PlatformIO-ESP32--S3-green?logo=platformio)
![Zero](https://img.shields.io/badge/Zero-Debian%20aarch64-orange)
![Board](https://img.shields.io/badge/board-M5Stack%20Cardputer%20ADV%20%2F%20Zero-blueviolet)
![LCD](https://img.shields.io/badge/LCD-144%C3%9748%201%3A1-blueviolet)
![License](https://img.shields.io/badge/license-GPL--2.0--or--later-blue)
![ROM](https://img.shields.io/badge/ROM-NOT%20INCLUDED-red)
[![Release](https://img.shields.io/github/v/release/sipjjeo/cardputer-adv-g850)](https://github.com/sipjjeo/cardputer-adv-g850/releases/latest)

> 🕰️ **1990 年代的夏普口袋电脑，被两套现役 M5Stack 硬件重新跑了起来：一套 ESP32-S3 单片机固件，一套 Linux aarch64 掌机应用。**

本项目把 **SHARP PC-G850** 系列口袋电脑模拟器分别移植到：

- **M5Stack Cardputer ADV**（ESP32-S3FN8，8 MB Flash，无 PSRAM，240×135 ST7789V2，56 键 TCA8418，microSD）——单片机固件，真机 ROM 直接 XIP 跑在 flash 分区里；
- **M5Stack Cardputer Zero**（RP3A0 四核 Cortex-A53，512 MB LPDDR2，1.9 寸 320×170 ST7789v3，46 键 TCA8418）——原生 Linux fbdev + evdev 应用，打包为 `.deb` 装进 APPLaunch。

📖 **机型背景与复刻原因**：见 [docs/PC-G850V.md](docs/PC-G850V.md) —— PC-G850V 规格、年代谱系、为什么选 Cardputer Zero 做现代复刻。

## 📌 两条移植线一览

| | Cardputer ADV（单片机固件） | Cardputer Zero（Linux 应用） |
|---|---|---|
| 目录 | `src/`、`tools/`、`platformio.ini` | [`zero/`](zero/) |
| 运行形态 | ESP32-S3 Arduino 固件，ROM 分区 XIP | Debian aarch64 `.deb`，APPLaunch 启动 |
| 屏幕 | 240×135，1:1 居中 144×48 LCD + 上下 HUD | 320×170 面板 UI，6 主题 + 3 塑料质感 + 8 页菜单 |
| 键盘 | 56 键 TCA8418，基础层 + Fn 层 | 46 键 TCA8418，Sym / Fn / Alt / Ctrl 多层映射 |
| 编译 | PlatformIO `pio run` | 交叉编译 `make BUILD=build/arm64` |
| 文档 | 本 README 下文 | [`zero/README.md`](zero/README.md) |
| Release 资产 | `cardputer-adv-g850-*.bin` 固件 | `g850zero_*_arm64.deb` + 图标 |

> ⚠️ **ROM 不随仓库分发**：SHARP PC-G850 系列 ROM 受版权保护，仓库内没有、也不会提供下载链接。请从自己合法拥有的真机 dump。

---

# 1. Cardputer ADV（ESP32-S3 固件）

把 PC-G850 模拟器移植到 **M5Stack Cardputer ADV**（ESP32-S3FN8，8 MB Flash，**无 PSRAM**，240×135 ST7789V2，56 键 TCA8418，microSD）上。
真机 ROM 直接 XIP 跑在 flash 分区里，一分钱 PSRAM 都不花 💸；屏幕中间是 **1:1 像素的 144×48 复古液晶玻璃**，上下黑边直接改造成带 6 套皮肤的「电竞 HUD 仪表盘」📟✨

![主界面 · PHOSPHOR 主题](docs/img/theme_phosphor.png)

## 🤩 这玩意儿能干嘛

- 🖥️ **1:1 像素液晶**：144×48 G850 玻璃居中 (48,43) 显示，一个像素都不糊、不拉伸，强迫症狂喜 😌
- 📟 **上下黑边 HUD**：模式大字（RUN/PRO/TEXT/CASL/OFF）+ 模拟速度 `x.xxX` + 细分速度条 + 电池电压 + 5 格电量条 + 17 个 G850 符号实时指示灯（激活 = 亮绿 + 琥珀下划线）
- 🎨 **6 套主题随时换**：`PHOSPHOR` `AMBER` `ICE` `VIOLET` `CRIMSON` `MONO`，主界面 `Fn + Aa` 或菜单里按 `T` 循环切换，NVS 自动记住，断电不丢 ✨
- ⌨️ **完整键盘映射**：Cardputer ADV 的 56 键 TCA8418 全部排进 G850 的 82 个键（基础层 + `Fn` 层），方向键、科学计算键、CLS、OFF 全都有
- 🔊 **蜂鸣器复活**：G850 的 BEEP 引脚 → M5.Speaker 发声，运行 `BEEP 3` 真的会「哔」🎵
- 💾 **microSD 导入 ROM**：把自备 `.ROM` 放 SD 卡根目录，主机菜单一按就自动刷进 flash 分区，永久 XIP
- 📡 **SIO 桥接**：EXT 14P（G13 TX / G15 RX）1200 8N1，模拟 G850 的 11 针串口
- 🛠️ **主机菜单 & 串口调试**：长按 ESC 900ms 呼出 6 卡片菜单（FILES/ROM/SIO/MON/AUDIO/SYS），串口 `c` 指令还能 4-bit 真彩抓屏
- 🤡 **贴心（且还原）的 ERROR 10 救援**：真机 RUN 模式下 `BEEP` 不带参数会报 ERROR 10 然后摆烂不认键；本固件检测到 ERROR 画面时，**再按一次回车 = 自动按 CLS** 满血复活，并闪字提示 `ERROR > PRESS ENTER TO CLEAR`

## 📸 六套皮肤，随便挑

| PHOSPHOR（默认 绿磷） | AMBER（琥珀 CRT） | ICE（冰蓝） |
|---|---|---|
| ![phosphor](docs/img/theme_phosphor.png) | ![amber](docs/img/theme_amber.png) | ![ice](docs/img/theme_ice.png) |

| VIOLET（霓虹紫） | CRIMSON（绯红） | MONO（单色白） |
|---|---|---|
| ![violet](docs/img/theme_violet.png) | ![crimson](docs/img/theme_crimson.png) | ![mono](docs/img/theme_mono.png) |

主机菜单同样跟着主题变色（`T` 键切换主题）：

![菜单](docs/img/menu.png)

真机复现：`BEEP` 回车 → ERROR 10 报错挥泪提示 → 回车一键清屏 → `3+2` → `5.` ✅

![ERROR 提示](docs/img/error_hint.png)
![恢复计算](docs/img/recovered.png)

## 🕹️ 按键指南（背不下来就截图）

### 基础层（直接对应真机）

| Cardputer ADV 键 | G850 键 |
|---|---|
| `ESC` | BRK / ON（短按）；**长按 900ms = 主机菜单** |
| `1`…`0`, `-`, `=`, `del` | 数字、MINUS、EQUAL、BACKSPACE |
| `Q`…`P`, `[`, `]` | 字母、左括号、右括号（`\` 见 Fn 层 ASTER） |
| `A`…`L`, `;` | 字母、SEMICOLON（分号） |
| `ok`（2 行 13 列，回车位） | RETURN / ENTER |
| `Z`…`M`, `,`, `.`, `/`, `space` | 字母、逗号、句号、斜杠、空格 |
| `ctrl` / `opt` / `alt` / `Aa` | 2NDF / CONST / MDF / SHIFT |

### `Fn` 功能层（直接按卡面蓝/橙小字对号入座）

| 组合 | G850 键 | 组合 | G850 键 |
|---|---|---|---|
| `Fn+ESC` | OFF（关机） | `Fn+Q/W/E/R/T/Y/U/I/O/P` | BASIC / TEXT / CLS / 2NDF / ANS / CONST / MDF / CAPS / KANA / PI |
| `Fn+1`…`Fn+0` | SIN COS TAN LN LOG SQR SQU HAT FE RCP | `Fn+[` / `Fn+]` / `Fn+\` | RCM / MPLUS / ASTER |
| `Fn+-` / `Fn+=` | DEG / PLUS | `Fn+;` / `Fn+'` | UP / NPR |
| `Fn+del` | INSERT | `Fn+,` / `Fn+.` / `Fn+/` | LEFT / DOWN / RIGHT |

### 主机功能快捷键

| 组合 | 作用 |
|---|---|
| 长按 `ESC`（900ms，任意状态） | 开关主机菜单（G850 卡死也能逃出来） |
| `Fn + Enter` | 打开主机菜单 |
| `Fn + Space` | 切换显示模式：`FULL 1:1` → `HOST UI` → `FIT 宽屏` 循环 |
| `Fn + Aa`（Shift） | 循环切换 6 套主题 🎨 |
| 菜单中 `T` | 循环切换主题 |
| 菜单中 `Fn+;` `Fn+,` `Fn+.` `Fn+/` | 上下左右选卡片 |
| 菜单中 `Enter` / `ESC` | 确认 / 返回 |

> ⚠️ `Fn + Space` 的 FIT 模式会把 144×48 放大到 240 宽（×1.667 最近邻），好看但糊；想原汁原味请留在 **FULL 1:1**。

## 🔧 编译 & 烧录（PlatformIO）

```bash
# 需要 PlatformIO（pip install platformio 或 VS Code 插件）
pio run                                   # 编译 (~90s)
pio run -t upload --upload-port COM8      # 烧录 (~25s，端口按实际改)
```

> 📦 **不想自己编译？** 直接到 [Releases](https://github.com/sipjjeo/cardputer-adv-g850/releases) 下载 `cardputer-adv-g850-v0.16.bin`（**只有固件，不含 ROM**）：已有本工程分区的机器用 `esptool --chip esp32s3 write_flash 0x10000 cardputer-adv-g850-v0.16.bin` 即可。

配置都在 [`platformio.ini`](platformio.ini)：

- `platform = espressif32@9.0.0`，`board = m5stack-stamps3`，`framework = arduino`
- 8MB qio flash，自定义分区表 [`partitions.csv`](partitions.csv)：`g850rom` 分区 384KB（0x410000）+ `storage` 3.5MB
- 依赖：`M5Cardputer@^1.1.1` / `M5Unified` / `M5GFX`
- 编译产物：RAM ~28.3%（92KB），Flash ~15.9%（666KB），8MB 机器毫无压力 🐘
- 附带 GitHub Actions（[`.github/workflows/build.yml`](.github/workflows/build.yml)），push 即自动编译出 `firmware.bin`

## 💾 ROM 怎么放（本仓库不包含 ROM！）

**法律提示 🚨：** SHARP PC-G850 的 ROM 受版权保护，仓库里没有、也不会提供、也别问我要下载链接 🙅

1. 自己从合法拥有的 PC-G850/G850S/G850V/G850VS 真机 dump 出 ROM（PC-G850V/VS 合并版 352KB，22 个 16KB bank）
2. 把 ROM 改名为 `G850.ROM`（或用 `PC-G850V.ROM` 等受支持的命名）放 microSD 卡根目录
3. 插卡上电，长按 `ESC` 进入菜单 → `1 FILES` → `Enter` 加载并刷写进 flash（自动重启）
4. 如果板上 `g850rom` 分区里已经有 ROM，开机直接 XIP 映射运行，无需 SD 卡 ⚡

也可以用串口 `W` 指令直接通过 USB CDC 把 ROM 写进 SD 并刷分区（见 `tools/upload_rom_serial.ps1`）。
支持大小：`0x4000` ~ `0x60000`，16KB 对齐（或带 64 字节 RAM 初始头）。

## 🧠 技术内幕（一句话版）

- 核心来自上游 [litchi-gh/pc-g850_emulator_pockecom](https://github.com/litchi-gh/pc-g850_emulator_pockecom) 的 `src/native`（C++17：`g850.cpp/h` + `z80.c/h` + `sio.h`），只做了必要的 MCU 适配补丁：
  - `-DG850_MCU` 关闭 LCD duty/scan 采样缓存（省 ~41KB RAM 和大量 CPU）
  - ROM 用 `esp_partition_mmap` 闪存 XIP，不再拷贝 352KB 到 RAM（无 PSRAM 板子的救命稻草 🩹）
  - 音频环形缓冲缩到 4096 字节
- 主循环按 8MHz Z80 实时配速（8 cycles/µs），实测跑到 ~0.8× 实时，HUD 上实时显示速度 EMA
- 键盘走 `M5Cardputer.Keyboard.keyList()`（TCA8418 + G11 中断），边沿检测 + `g_cellKey` 锁存按下时的 G850 键码保证释放能对上
- 渲染：`M5Canvas` 240×135 16bpp sprite，50ms（~20fps）刷一次，HUD 也在这个节奏下重绘
- 串口调试命令（115200）：`m` 菜单、`d` 详情页、`s` 1-bit 截图、`c` 真彩截图（`SHOTC` 4-bit 调色板 dump，配 `tools/shot2color.js`）、`k`+字节 注入 G850 键码、`t` 切主题、`v` 切视图、`W` 上传 ROM

目录速览：

```
src/main.cpp              主机 UI / HUD / 主题 / 菜单 / 键盘映射 / 串口命令
src/core/g850.cpp|h       G850 机型核心（上游移植）
src/core/z80.c|h          Z80 CPU（superzazu/z80，MIT）
src/core/sio.h            11 针串口桥
tools/                    主机模拟器 / 截图转换 / 串口小工具
docs/img/                 README 截图
```

## 🐙 搞怪 FAQ

**Q: 我输入 `beep` 回车后屏幕写着 `ERROR 10`，然后按回车/字母都没反应，是不是卡死了？😱**
A: 没死，这是真机 PC-G850 的 ROM 本色出演 🤡。RUN 模式里 `BEEP` 必须带参数（如 `BEEP 3`），单写 `BEEP` 就是语法错误 ERROR 10；真机报错后会忽略所有普通键，直到按 CLS 才清屏。本固件专门做了救援：**报错后再按一次回车 = 自动按 CLS**，底栏还会闪 `ERROR > PRESS ENTER TO CLEAR` 提示。也可以按 `Fn+E`（CLS）或 `Fn+,`（召回上一行）。

**Q: 屏幕两边为啥有黑边？不能全屏吗？**
A: 严格 1:1 时 144×2 = 288 > 240，物理上塞不满 🤷 所以黑边被我们改造成了 HUD 仪表盘。真的想宽屏可以 `Fn+Space` 切 FIT 模式（会拉伸）。

**Q: 为什么一开机显示 `MEMORY CLEAR O.K.? (Y/N)`？**
A: 这是真机 ROM 的正常开机流程：按 `Y`（Y 键），再按空格或其他键就进 RUN 模式啦。

**Q: OFF 状态下怎么开机？**
A: 短按 `ESC`（G850 的 BRK/ON 键），或者菜单 → `6 SYS` → Enter 重置模拟器。

**Q: 我能拿它跑 C 语言 / 汇编吗？**
A: 能！ROM 里的 BASIC、C 编译器（CASL 等）都是原汁原味的，换个模式（`Fn+Q` BASIC / `Fn+W` TEXT）就行 —— 条件是你有个好使的脑子和一双手指 🤓。

**Q: 升级固件会丢我的主题/视图设置吗？**
A: 不会，都在 NVS 的 `g850` 命名空间里（`theme`、`view`、`romsz`、`romname`）。除非你 `pio run -t erase` 💣。

## 📡 SIO 桥接（给硬核玩家的彩蛋）

- 引脚：EXT 14P 的 **G13 = TX，G15 = RX**，1200 8N1，无流控
- 菜单 → `3 SIO` → Enter 开关 link；HUD 底栏显示 `SIO ON/OFF`
- 想接真机 PC-G850 的 11 针串口？**不是直连！** G850 那边是 RS-232C 电平逻辑，需要 74HCT14 反相 + 分压/电平转换，别把 5V 怼进 ESP32 😵；接另一块 UART 模块或 USB-TTL 则直接可用

---

# 2. Cardputer Zero（Linux aarch64 应用）

`zero/` 目录是同一模拟器核心的 **原生 Linux 移植**：不套 LVGL/SDL，直接 `/dev/fbN` 帧缓冲（自动探测，优先 st7789/mipi/panel/dbid，实测 320×170）+ 原生 evdev 键盘输入，打包成 APPLaunch 可安装的 `.deb`。

- 320×170 RGB565 面板 UI：塑料颗粒质感、倒角阴影、LCD 扫描线、6 套屏幕主题、3 种塑料外壳质感、8 页菜单；
- 46 键 TCA8418 键盘经 Sym / Fn / Alt / Ctrl 多层映射覆盖 G850 全部 82 键；
- 支持无头自测：`--selftest` 48 项断言，真机 uinput 码流注入验证打印符号、速度切换、菜单、Esc 退出全通过。

📄 完整构建、打包、安装、键位表与真机验证记录：[`zero/README.md`](zero/README.md)。

## ⚖️ 致谢与许可证

- 模拟器核心：[litchi-gh/pc-g850_emulator_pockecom](https://github.com/litchi-gh/pc-g850_emulator_pockecom)（GPL-2.0-or-later）
- Z80 CPU：[superzazu/z80](https://github.com/superzazu/z80)（MIT，© 2019 Nicolas Allemand）
- PC-G850 机型部分：g800（© 2011~2017 maruhiro，BSD-2-Clause）
- 本项目整体以 **GPL-2.0-or-later** 发布，详见 [`LICENSE`](LICENSE) 与 [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md)
- **ROM 不在本仓库内**，版权归 SHARP 所有 📼

> 用爱发电，用现代掌机考古 🦕 玩得开心！
