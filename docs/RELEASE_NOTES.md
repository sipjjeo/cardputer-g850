# 🕹️ Cardputer ADV × SHARP PC-G850 固件 v0.16

> **本 Release 只包含 Cardputer ADV 固件 `cardputer-adv-g850-v0.16.bin`，不包含任何 ROM 文件** 🚫📼
> SHARP PC-G850 系列 ROM 受版权保护，请自行从合法拥有的真机 dump，并放到 microSD 卡根目录 `G850.ROM`。

## ✨ 本版亮点（fw0.16）

- 🎨 **6 套主题**：`PHOSPHOR`（默认）/ `AMBER` / `ICE` / `VIOLET` / `CRIMSON` / `MONO`，主界面 `Fn + Aa` 或主机菜单按 `T` 循环切换，NVS 自动记住
- 📟 **上下 HUD 仪表盘**：RUN/PRO/TEXT/CASL 大字模式、实时速度 `x.xxX`、电池电压 + 5 格电量、17 个 G850 符号指示灯
- 🚨 **ERROR 救援**：报错画面再按回车 = 自动按 CLS 清屏，底栏闪烁 `ERROR > PRESS ENTER TO CLEAR`（治好了 RUN 模式下 `BEEP` → `ERROR 10` 后按键装死的祖传毛病）
- ⌨️ **完整 82 键映射**：Cardputer ADV 56 键 TCA8418，基础层 + `Fn` 功能层，方向键 / CLS / OFF / 科学计算键全齐
- 🛠️ **主机菜单**：长按 `ESC` 900ms 呼出（FILES / ROM / SIO / MON / AUDIO / SYS），`Fn + Space` 切换视图（FULL 1:1 / HOST UI / FIT）
- 🔊 **蜂鸣器**：G850 BEEP → M5.Speaker，`BEEP 3` 真的会「哔」
- 💾 **SD 卡导入 ROM**：`G850.ROM` 放 SD 根目录，菜单 `1 FILES` 一键刷入 flash 分区（XIP 映射，无需 PSRAM）
- 📡 **SIO 串口桥**：EXT 14P（G13 TX / G15 RX，1200 8N1）+ 串口调试命令（`m` 菜单、`c` 真彩抓屏、`k` 按键注入、`t` 主题、`v` 视图、`W` 上传 ROM）

## 📦 烧录说明

- **已刷过本工程（已有引导程序 + 分区表）的 Cardputer ADV**：
  ```bash
  esptool --chip esp32s3 write_flash 0x10000 cardputer-adv-g850-v0.16.bin
  ```
- **全新机器 / 想从零完整烧录**：建议克隆仓库，用 PlatformIO 执行 `pio run -t upload`（会一并烧写 bootloader、分区表和固件）
- 分区表为 8MB Flash：`nvs 0x9000/0x5000`、`otadata 0xe000/0x2000`、`app0 0x10000/0x400000`、`g850rom 0x410000/0x60000`、`storage 0x470000/0x390000`

## 🔑 上手指南

- 首次开机若屏幕显示 `MEMORY CLEAR O.K.? (Y/N)`：按 `Y`，再按空格进入 RUN 模式
- 放 ROM：microSD 根目录放 `G850.ROM` → 长按 `ESC` 进菜单 → `1 FILES` → `Enter`
- 主题：`Fn + Aa` 循环；视图：`Fn + Space` 循环
- 真机 ROM 在 RUN 模式下 `BEEP` 不带参数必然 `ERROR 10`（真机也会故意无视按键直到 CLS），本固件报错后按回车即清屏复活

## ⚖️ 许可与致谢

- 本项目以 **GPL-2.0-or-later** 发布，详见仓库 `LICENSE` 与 `THIRD_PARTY_NOTICES.md`
- 模拟器核心：[litchi-gh/pc-g850_emulator_pockecom](https://github.com/litchi-gh/pc-g850_emulator_pockecom)；Z80：[superzazu/z80](https://github.com/superzazu/z80)（MIT）
- **ROM 不在本 Release / 本仓库内**，版权归 SHARP 所有 📼