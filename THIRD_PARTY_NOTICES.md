# 第三方代码与许可证 / Third-Party Notices

本项目的核心模拟器代码来自 **litchi-gh/pc-g850_emulator_pockecom**（GPL-2.0-or-later），
并移植到 M5Stack Cardputer ADV（ESP32-S3）平台。各部分的版权与许可证如下：

| 组件 | 位置 | 许可证 | 来源 |
|---|---|---|---|
| 上游模拟器 / SIO / 整体框架 | `src/core/g850.cpp`, `src/core/g850.h`, `src/core/sio.h` | 整体 GPL-2.0-or-later；g850.cpp/h 内保留 BSD-2-Clause 原文 | [litchi-gh/pc-g850_emulator_pockecom](https://github.com/litchi-gh/pc-g850_emulator_pockecom) |
| Z80 CPU 内核 | `src/core/z80.c`, `src/core/z80.h`（另见 `z80-LICENSE.txt`, `z80-SOURCE.txt`） | MIT（Copyright (c) 2019 Nicolas Allemand） | [superzazu/z80](https://github.com/superzazu/z80)（已做移植改动，见 z80-SOURCE.txt） |
| PC-G850 机型部分（端口、液晶、按键、中断、定时器、蜂鸣器） | `src/core/g850.cpp`, `src/core/g850.h` | BSD-2-Clause（原文在 g850.cpp 文件头） | g800（Copyright 2011~2017 maruhiro）Java 版移植 |
| Cardputer ADV 适配层：屏幕 HUD、主题、菜单、键盘、蜂鸣器、串口命令 | `src/main.cpp`, `src/font5x7.h`, `tools/` | GPL-2.0-or-later（同本项目） | 本项目新增 |

## 本项目

- 本仓库整体以 **GPL-2.0-or-later** 发布，见根目录 [`LICENSE`](LICENSE)。
- 核心文件 `src/core/g850.cpp` 文件头保留了 g800 的 BSD-2-Clause 许可声明，`src/core/z80-LICENSE.txt` 为 MIT 原文。

## ROM 镜像

**本仓库不包含任何 SHARP 的 ROM 镜像。** PC-G850 系列的 ROM 是 SHARP 的著作权物，
请从你合法拥有的真机自行 dump（PC-G850V/VS 合并 ROM 为 352KB / 22 个 16KB bank）。
## Cardputer Zero PockEmul 移植分支（`pockemul-zero` / `zero-pockemul/`）

`zero-pockemul/` 是 **PockEmul** 的 SHARP PC-G850V 机型核心向 Cardputer Zero（独立 aarch64 Linux 应用）的移植：

| 组件 | 位置 | 许可证 | 来源 |
|---|---|---|---|
| PC-G850V 机型核心（端口、存储体切换、键盘矩阵、11 针接口、中断） | `zero-pockemul/src/core/g850.cpp`, `g850.h` | GPL（PockEmul 项目整体许可）；整体 GPL-2.0-or-later | [matsumo/PockEmul](https://github.com/matsumo/PockEmul)（commit `898c891`）`src/machine/sharp/g850v.cpp` |
| SED1560 LCD 控制器状态机 | `zero-pockemul/src/core/g850.cpp` | 同上 | `src/cpu/sed1560.cpp`, `sed1560.h` |
| G850 液晶像素映射与 17 个状态符号 | `zero-pockemul/src/core/g850.cpp` | 同上 | `src/lcd/Lcdc_g850.cpp`, `Lcdc_g850.h` |
| CE-126P 打印机/绘图仪/RMT 开关（11 针端口状态机、字符命令解析） | `zero-pockemul/src/core/periph.cpp`, `periph.h`, `ce126_font.h` | 同上 | `src/machine/sharp/Ce126.cpp`, `Ce126.h`（5×7 字体为对照 ROM 点阵与 PockEmul 字模独立整理） |
| CE-152 磁带机（16 kHz WAV 录音/回放、PWM 脉宽编解码） | `zero-pockemul/src/core/periph.cpp`, `periph.h` | 同上 | `src/machine/sharp/ce152.cpp`, `ce152.h` |
| Z80 CPU 内核 | `zero-pockemul/src/core/z80.c`, `z80.h` | MIT（Copyright (c) 2019 Nicolas Allemand） | [superzazu/z80](https://github.com/superzazu/z80)（取自本仓库 `zero/` 的 PAGED 版） |
| 应用界面外壳（fbdev、主题、菜单、键盘映射）、字体、打包 | `zero-pockemul/src/main.cpp`, `src/font5x7.h`, `packaging/` | GPL-2.0-or-later（同本项目） | 复用本仓库 `zero/` 的 Cardputer Zero 外壳 |

说明：PockEmul 上游 2017 年快照未在仓库根目录放置 LICENSE 文件，机型/液晶/控制器源文件也无逐文件版权头；
本移植按其项目整体 GPL 许可使用，并在此声明来源。如后续取得上游明确的版本许可声明，以该声明为准。
PockEmul 的 Qt 前端与 `cpu/z80.cpp` 未使用（CPU 用 superzazu/z80）。
