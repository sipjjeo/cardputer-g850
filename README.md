# 🕹️ SHARP PC-G850 模拟器 · Cardputer ADV / Cardputer Zero 双平台

![PlatformIO](https://img.shields.io/badge/PlatformIO-ESP32--S3-green?logo=platformio)
![Zero](https://img.shields.io/badge/Zero-Debian%20aarch64-orange)
![Board](https://img.shields.io/badge/board-M5Stack%20Cardputer%20ADV%20%2F%20Zero-blueviolet)
![LCD](https://img.shields.io/badge/LCD-144%C3%9748%201%3A1-blueviolet)
![License](https://img.shields.io/badge/license-GPL--2.0--or--later-blue)
![ROM](https://img.shields.io/badge/ROM-NOT%20INCLUDED-red)
[![Release](https://img.shields.io/github/v/release/sipjjeo/cardputer-g850)](https://github.com/sipjjeo/cardputer-g850/releases/latest)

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
| 屏幕 | 240×135，三段式 UI（顶条 / 144×48 LCD / 底栏），6 主题 + 3 塑料 + 9 项菜单（对齐 Zero v0.8.0） | 320×170 面板 UI，6 主题 + 3 塑料质感 + 9 项菜单 |
| 键盘 | 56 键 TCA8418，基础层 + Fn 层 | 46 键 TCA8418，Sym / Fn / Alt / Ctrl 多层映射 |
| 编译 | PlatformIO `pio run` | 交叉编译 `make BUILD=build/arm64` |
| 文档 | 本 README 下文 | [`zero/README.md`](zero/README.md) |
| Release 资产 | `cardputer-adv-g850-*.bin` 固件 | `g850zero_*_arm64.deb` + 图标 |

> ⚠️ **ROM 不随仓库分发**：SHARP PC-G850 系列 ROM 受版权保护，仓库内没有、也不会提供下载链接。请从自己合法拥有的真机 dump。

---

# 1. Cardputer ADV（ESP32-S3 固件）

把 PC-G850 模拟器移植到 **M5Stack Cardputer ADV**（ESP32-S3FN8，8 MB Flash，**无 PSRAM**，240×135 ST7789V2，56 键 TCA8418，microSD）上。
真机 ROM 直接 XIP 跑在 flash 分区里；从 **fw 0.17** 起，主机 UI 全面对齐 **PockEmul Zero v0.8.0**：同一套 14px 顶条 / 102px LCD 视口 / 16px 底栏的三段式 240×135 布局、同一份 5×7 像素字形、同一套塑料颗粒底纹与 6 主题 × 3 塑料配色、同一套 9 项 ROOT 菜单 🎛️✨

![主界面 · PHOSPHOR 主题](docs/img/theme_phosphor.png)

## 🤩 这玩意儿能干嘛

- 🖥️ **LCD 三档缩放 + 抗锯齿渲染**（fw 0.18）：`FIT 5:3`（240×80，满宽，1.67×）、`FIT 3:2`（216×72，四边斜边完整，1.5×）、`1X PIXEL`（144×48，真 1:1 点对点）。非整数档用**面积覆盖率抗锯齿上采样**：每个目标像素 = 其覆盖的源像素点阵面积，在 LCD 背景色与前景色之间插值 256 级，字笔画粗细均匀、斜边平滑，不再是 2-2-1 的锯齿阶梯 😌
- 📟 **三段式 HUD（对齐 Zero）**：顶条 = 信号点 + `G850V` 机型 tag + 模式芯片（BASIC/RUN/PRO/TEXT/CASL）+ 居中 `MENU` 徽章 + 实测速度 + 电量百分比；底栏 = 当前页按键图例（ERROR 画面时变成 `ERROR  PRESS ENTER TO CLEAR`）
- 🪟 **9 项 ROOT 菜单**：`MACHINE / THEME / DISPLAY / KEYMAP / SPEED / AUDIO / DEVICES / SYSTEM / ABOUT`，选中项右侧实时说明；MACHINE 列表（1 PORTED，其余 6 项 `- SOON`）→ MACHINE DETAIL → SWITCH / REBOOT 确认框 → ROM 指南页，一整套都有
- 🎨 **6 主题 × 3 塑料**：主题 `PHOSPHOR` `AMBER` `ICE` `VIOLET` `CRIMSON` `MONO`，塑料 `GRAPHITE` `BEIGE` `SMOKE`；进 THEME 页后移动焦点即实时预览，NVS 自动记住
- ⚙️ **DISPLAY**：`LCD SCALE`（FIT 5:3 / FIT 3:2 / 1X PIXEL）、`LCD STRIPES` LCD 扫描线、`GRID 8PX` 调试网格（叠在最上层）
- ⏱️ **SPEED**：`1.00X / 1.50X / 2.00X / 3.00X / 5.00X` 五档节流目标 + `PAUSE`；顶栏永远显示实测 EMA 倍率。⚠️ 实话说：ADV 无 PSRAM，模拟器算力上限约 **0.8× 实时**，所以 2.00X–5.00X 实际都被硬件卡在上限，只有 `1.00X` 和 `PAUSE` 有真实节流意义
- 🔊 **AUDIO**：`MUTE` / `VOLUME`（0–10）/ `BEEP SOUND`，G850 的 BEEP → M5.Speaker，运行 `BEEP 3` 真的会「哔」🎵
- 🔌 **DEVICES**：`SIO LINK` / `SIO BAUD`（1200 / 2400 / 4800 / 9600）；`CE-126P` 打印机、`CE-152` 磁带机显示 `SOON`（需 PockEmul 核心）
- 💾 **microSD 导入 ROM**：ROM 指南页按 `R` 重扫 SD（找 `/G850.ROM`、`/PC-G850V.ROM`、`/G850/`），找到后自动刷写 `g850rom` 分区并重启，永久 XIP
- ⌨️ **完整 82 键映射**（见下表），另加宿主机组合键：长按 `ESC` **700ms** 呼出/关闭菜单（任意页面，带进度条）、`Fn+Enter` 开关菜单、`Fn+Space` 切 LCD 缩放、`Fn+Shift` 切主题、菜单内 `Fn+; , . /` 当方向键、`Enter` 确认、`ESC` 返回
- 🤡 **贴心的 ERROR 10 救援**：真机 ROM 在 RUN 模式下 `BEEP` 不带参数会报 ERROR 10 然后不认键；本固件检测到 ERROR 画面时，**再按一次回车 = 自动按 CLS** 满血复活
- 🛠️ **串口调试**（115200）：`m` 菜单、`d` 菜单页循环、`c` 真彩抓屏（`SHOTC2` 240×135 RGB565 原始帧 64800 字节）、`s` 1-bit 抓屏、`k`+键码 注入、`b` 跑分、`W` 串口传 ROM、`v` 缩放 / `t` 主题 / `p` 塑料 / `x` 条纹 / `g` 网格、`q` LCD 视口像素统计、`z` 帧缓冲字节序自检

## 📸 主题 & 菜单画廊

| PHOSPHOR（默认 绿磷） | AMBER（琥珀 CRT） | ICE（冰蓝） |
|---|---|---|
| ![phosphor](docs/img/theme_phosphor.png) | ![amber](docs/img/theme_amber.png) | ![ice](docs/img/theme_ice.png) |

| VIOLET（霓虹紫） | CRIMSON（绯红） | MONO（单色白） |
|---|---|---|
| ![violet](docs/img/theme_violet.png) | ![crimson](docs/img/theme_crimson.png) | ![mono](docs/img/theme_mono.png) |

ROOT 主机菜单（9 项，右侧是当前项的说明）：

![菜单](docs/img/menu.png)

| MACHINE 列表 | MACHINE DETAIL | SWITCH 确认框 |
|---|---|---|
| ![MACHINE](docs/img/menu_machine.png) | ![DETAIL](docs/img/menu_detail.png) | ![confirm](docs/img/menu_confirm.png) |

| ROM 指南（无 ROM） | THEME（6 主题 + 3 塑料） | DISPLAY |
|---|---|---|
| ![ROM](docs/img/menu_rom.png) | ![THEME](docs/img/menu_theme.png) | ![DISPLAY](docs/img/menu_display.png) |

| KEYMAP（BASE/FN/HOST） | SPEED（5 档 + PAUSE） | AUDIO |
|---|---|---|
| ![KEYMAP](docs/img/menu_keymap.png) | ![SPEED](docs/img/menu_speed.png) | ![AUDIO](docs/img/menu_audio.png) |

| DEVICES | SYSTEM | ABOUT |
|---|---|---|
| ![DEVICES](docs/img/menu_devices.png) | ![SYSTEM](docs/img/menu_system.png) | ![ABOUT](docs/img/menu_about.png) |

| 主屏 · 无 ROM | REBOOT 确认（默认 NO） | ERROR 10 提示 / 一键恢复 |
|---|---|---|
| ![no rom](docs/img/main_norom.png) | ![quit](docs/img/menu_quit.png) | ![error](docs/img/error_hint.png) ![recovered](docs/img/recovered.png) |

> 以上截图均由 fw0.17 的固件渲染代码在主机侧 1:1 输出后 3× 最近邻放大，未做任何后期。

## 🕹️ 按键指南（背不下来就截图）

### 基础层（直接对应真机）

| Cardputer ADV 键 | G850 键 |
|---|---|
| `ESC` | BRK / ON（短按）；**长按 700ms = 主机菜单** |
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
| 长按 `ESC`（700ms，任意状态） | 开关主机菜单（显示进度条；G850 卡死也能逃出来） |
| `Fn + Enter` | 打开 / 关闭主机菜单 |
| `Fn + Space` | 循环 LCD 缩放：`FIT 5:3` → `FIT 3:2` → `1X PIXEL`（立即存 NVS） |
| `Fn + Aa`（Shift） | 循环切换 6 套主题 🎨 |
| 菜单内 `Fn+;` `Fn+,` `Fn+.` `Fn+/` | 方向键（↑↓ 移动焦点，←→ 在选项行改值 / 切 Tab） |
| 菜单内 `Enter` / `ESC`（短按） | 确认 / 返回 |

> 📐 ADV 的 240×135 屏（LCD 视口高 102，y=15..116）放 144×48 点阵：`FIT 5:3` 放大到 240×80（1.67×，满宽，按整屏宽居中，y=26）、`FIT 3:2` 放大到 216×72（1.5×，四周斜边框完整，y=30）、`1X PIXEL` 原始 144×48（y=42）。前两档逐像素做面积覆盖率插值（抗锯齿），`1X PIXEL` 是严格点对点。Zero（320×170 屏）仍保留 2×/2.22×/1× 三档最近邻。

## 🔧 编译 & 烧录（PlatformIO）

```bash
# 需要 PlatformIO（pip install platformio 或 VS Code 插件）
pio run                                   # 编译 (~90s)
pio run -t upload --upload-port COM8      # 烧录 (~25s，端口按实际改)
```

> 📦 **不想自己编译？** 直接到 [Releases](https://github.com/sipjjeo/cardputer-g850/releases) 下载（**都不含 ROM**）：
>
> | 资产 | 烧录地址 | 适用场景 |
> |---|---|---|
> | `cardputer-adv-g850-v0.18-merged.bin` | **0x0** | **推荐**：整合版（bootloader + 分区表 + OTA 数据 + 固件），M5Burner 自定义固件 / 全新或分区被擦过的机器。`esptool --chip esp32s3 write_flash 0x0 cardputer-adv-g850-v0.18-merged.bin` |
> | `cardputer-adv-g850-v0.18.bin` | 0x10000 | 仅 app，只给已有本工程 bootloader + 分区表的机器做更新：`esptool --chip esp32s3 write_flash 0x10000 cardputer-adv-g850-v0.18.bin` |
>
> ⚠️ 纯固件（不带 `merged`）**不能**刷到 0x0，会覆盖 bootloader 导致黑屏。整合版只写到 0x10000+固件末尾，不碰 `0x410000` 的 ROM 分区；用 M5Burner 整片擦除后再刷的，需要重新放 `G850.ROM` 到 SD 根目录（或单独写回 `0x410000`）。

配置都在 [`platformio.ini`](platformio.ini)：

- `platform = espressif32@9.0.0`，`board = m5stack-stamps3`，`framework = arduino`
- 8MB qio flash，自定义分区表 [`partitions.csv`](partitions.csv)：`g850rom` 分区 384KB（0x410000）+ `storage` 3.5MB
- 依赖：`M5Cardputer@^1.1.1` / `M5Unified` / `M5GFX`
- 编译产物：RAM ~28.3%（92,672 B），Flash ~16.1%（674,463 B）
- 附带 GitHub Actions（[`.github/workflows/build.yml`](.github/workflows/build.yml)），push 即自动编译出 `firmware.bin`

## 💾 ROM 怎么放（本仓库不包含 ROM！）

**法律提示 🚨：** SHARP PC-G850 的 ROM 受版权保护，仓库里没有、也不会提供、也别问我要下载链接 🙅

1. 自己从合法拥有的 PC-G850/G850S/G850V/G850VS 真机 dump 出 ROM（PC-G850V/VS 合并版 352KB，22 个 16KB bank）
2. 把 ROM 改名为 `G850.ROM`（或用 `PC-G850V.ROM` 等受支持的命名）放 microSD 卡根目录（或 `/G850/` 目录）
3. 插卡上电，长按 `ESC` 700ms 进菜单 → `MACHINE` → `Enter` → `PC-G850V` → `Enter`；处于 `o NO ROM` 状态时会进 ROM 指南页，按 `R` 重扫 SD，找到即自动刷写 `g850rom` 分区并重启
4. 如果板上 `g850rom` 分区里已经有 ROM，开机直接 XIP 映射运行，无需 SD 卡 ⚡

也可以用串口 `W` 指令直接通过 USB CDC 把 ROM 写进 SD 并刷分区（见 `tools/upload_rom_serial.ps1`）。
支持大小：`0x4000` ~ `0x60000`，16KB 对齐（或带 64 字节 RAM 初始头）。

## 🧠 技术内幕（一句话版）

- 核心来自上游 [litchi-gh/pc-g850_emulator_pockecom](https://github.com/litchi-gh/pc-g850_emulator_pockecom) 的 `src/native`（C++17：`g850.cpp/h` + `z80.c/h` + `sio.h`），只做了必要的 MCU 适配补丁：
  - `-DG850_MCU` 关闭 LCD duty/scan 采样缓存（省 ~41KB RAM 和大量 CPU）
  - ROM 用 `esp_partition_mmap` 闪存 XIP，不再拷贝 352KB 到 RAM（无 PSRAM 板子的救命稻草 🩹）
  - 音频环形缓冲缩到 4096 字节
- 主循环按 8MHz Z80 实时配速（8 cycles/µs × 档位倍率），实测跑到 ~0.8× 实时，顶条实时显示速度 EMA
- 主机 UI 直接写 `M5Canvas` sprite 的 RGB565 缓冲：自写 `fbPixel/fbFill/fbFrame/fbBlend/fbDarken`，5×7 像素字形一律 1×（x 步进 6），塑料底纹用与设计原型同款 LCG 逐帧噪声
- 页面状态机 15 个页面：`MAIN / ROOT / MACH / MDETAIL / MCONFIRM / MROM / THEME / DISPLAY / KEYMAP / SPEED / AUDIO / DEVICES / SYSTEM / ABOUT / QUIT`；菜单打开时暂停模拟器并释放 G850 按键；`REBOOT DEVICE?` 默认焦点是 `NO`（防误触），`SWITCH MACHINE` 默认 `CANCEL`
- 设置存 NVS `g850` 命名空间 `cfgver=3`（`theme / plastic / scale / speed / volume / stripes / grid / paused / muted / beep / baud`）；从旧版升级自动迁移：v0.17（cfgver 2）的 `scale=1`（1:1 PX）→ 新模式 `2`（1X PIXEL），其余 → `0`（FIT 5:3）；v0.16 及更早的旧 `view` 键清掉并落到 `0`
- 键盘走 `M5Cardputer.Keyboard.keyList()`（TCA8418 + G11 中断），边沿检测 + `g_cellKey` 锁存按下时的 G850 键码保证释放能对上
- 渲染：`M5Canvas` 240×135 16bpp sprite，主循环约 20fps 刷一次，整个 UI 每帧重绘；LCD 视口按 `lcdGeo()`（`FIT 5:3` 240×80@(0,26) / `FIT 3:2` 216×72@(12,30) / `1X PIXEL` 144×48@(48,42)）用 `AxisSpan` 逐轴覆盖率映射渲染，非整数档走 256 级 `lcdBg→lcdFg` LUT 抗锯齿（每像素最多跨 2×2 源点，权重 1/256 定点）；条纹按源列等比映射
- 串口调试命令（115200）：`m` 菜单、`d` 菜单页循环、`s` 1-bit 截图、`c` 真彩截图（`SHOTC2 240 135 RGB565LE` + 64800 字节原始帧）、`k`+字节 注入 G850 键码、`t` 主题、`v` 缩放（FIT 5:3 → FIT 3:2 → 1X PIXEL）、`p` 塑料、`x` 条纹、`g` 网格、`q` LCD 视口像素统计、`z` 帧缓冲字节序自检、`b` 跑分、`W` 上传 ROM
- 主机侧像素验收：用 g++ + 桩 HAL 编译同一份 `src/main.cpp`，把 15 个页面 + 6 主题×3 塑料 + 条纹/网格共 37 帧与设计原型（换成同一字库、同一状态）逐像素比对，除 RGB565 量化误差（≤7/255）外 0 差异

目录速览：

```
src/main.cpp              主机 UI / 菜单 / 主题 / 键盘映射 / 串口命令
src/core/g850.cpp|h       G850 机型核心（上游移植）
src/core/z80.c|h          Z80 CPU（superzazu/z80，MIT）
src/core/sio.h            11 针串口桥
src/font5x7.h             5×7 点阵字库（列主序）
tools/                    主机模拟器 / 截图转换 / 串口小工具
docs/img/                 README 截图（由固件渲染输出）
```

## 🐙 搞怪 FAQ

**Q: 我输入 `beep` 回车后屏幕写着 `ERROR 10`，然后按回车/字母都没反应，是不是卡死了？😱**
A: 没死，这是真机 PC-G850 的 ROM 本色出演 🤡。RUN 模式里 `BEEP` 必须带参数（如 `BEEP 3`），单写 `BEEP` 就是语法错误 ERROR 10；真机报错后会忽略所有普通键，直到按 CLS 才清屏。本固件专门做了救援：**报错后再按一次回车 = 自动按 CLS**，底栏会闪 `ERROR  PRESS ENTER TO CLEAR` 提示。也可以按 `Fn+E`（CLS）或 `Fn+,`（召回上一行）。

**Q: 屏幕两边为啥不铺满？能变大吗？**
A: 能！fw 0.18 起有三档缩放：`FIT 5:3`（240×80，满宽 1.67×）、`FIT 3:2`（216×72，斜边完整 1.5×，默认推荐）、`1X PIXEL`（144×48 原始点对点）。前两档是面积覆盖率抗锯齿插值，字大且平滑；菜单 `DISPLAY → LCD SCALE` 或 `Fn+Space` 随时切。整数 2× 需要 288 宽，240 的屏幕物理上塞不下，所以不给整数档。

**Q: 为什么一开机显示 `MEMORY CLEAR O.K.? (Y/N)`？**
A: 这是真机 ROM 的正常开机流程：按 `Y`（Y 键），再按空格或其他键就进 RUN 模式啦。

**Q: OFF 状态下怎么开机？**
A: 短按 `ESC`（G850 的 BRK/ON 键），或者菜单 → `SYSTEM` → `SOFT RESET (HOT)`。

**Q: 我能拿它跑 C 语言 / 汇编吗？**
A: 能！ROM 里的 BASIC、C 编译器（CASL 等）都是原汁原味的，换个模式（`Fn+Q` BASIC / `Fn+W` TEXT）就行 —— 条件是你有个好使的脑子和一双手指 🤓。

**Q: 升级固件会丢我 v0.16 的主题/视图设置吗？**
A: 不会，都在 NVS 的 `g850` 命名空间里；升级到 `cfgver=3` 时主题、塑料、音量等都保留，缩放自动迁移（v0.17 的 `1:1 PX` → `1X PIXEL`，`FIT INT` → `FIT 5:3`），v0.16 的旧 `view` 键会被清掉。除非你 `pio run -t erase` 💣。

**Q: SPEED 选 5.00X 怎么也没变快？**
A: 顶栏显示的是实测速度；ADV 这块芯片（无 PSRAM）的模拟器上限就在 ~0.8× 实时附近，5 档只是节流目标，超过硬件上限的档位只是一样的满速。想省电/降温可以调低档位或 `PAUSE`。

## 📡 SIO 桥接（给硬核玩家的彩蛋）

- 引脚：EXT 14P 的 **G13 = TX，G15 = RX**，8N1，无流控
- 菜单 → `DEVICES` → `SIO LINK` 开关 link、`SIO BAUD` 切 1200/2400/4800/9600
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
