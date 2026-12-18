# 📤 M5Burner 上传资料包（v0.16）

> 入口：M5Burner 桌面版 → 左下角 `USER CUSTOM` → `Publish`（需先登录 M5Stack 社区账号）；
> 也可在网页版 https://burner.m5stack.com 登录后发布。以下字段对应官方发布表单 `Name / Version / Description / Device Type / Github / FirmWare / Cover`。

## 一、表单逐项填写

| 字段 | 填写内容 |
|---|---|
| **Name** | `PC-G850 Emulator for Cardputer ADV` |
| **Version** | `0.16` |
| **Device Type** | `Cardputer`（M5Burner 分类里选 Cardputer；若下拉列表有单独的 `Cardputer ADV` 则优先选它） |
| **Github** | `https://github.com/sipjjeo/cardputer-adv-g850` |
| **FirmWare** | 本目录下 `cardputer-adv-g850-v0.16-merged.bin`（759,856 字节，含 bootloader@0x0 + 分区表@0x8000 + 固件@0x10000，从 0x0 整包烧录）<br>⚠️ 若上传器拒收单文件，就先用 M5Burner 给机器刷好固件，再用 `USER CUSTOM → Export Firmware` 导出官方格式包作为 FirmWare 上传 |
| **Cover** | 本目录下 `cover.png`（1200×800，3:2，2.1 MB）或 `cover.jpg`（268 KB，更保险）；方图备用 `cover_square.png` / `cover_square.jpg` |

## 二、Description（可直接复制，中英双语）

```
🕹️ 把夏普 SHARP PC-G850 口袋电脑塞进 Cardputer ADV！
A SHARP PC-G850 pocket computer emulator for M5Stack Cardputer ADV (ESP32-S3FN8, 8MB Flash, NO PSRAM).

✨ fw0.16 highlights
• 1:1 pixel 144x48 retro LCD + live HUD (mode / speed / battery / 17 G850 status symbols)
• 6 themes: PHOSPHOR / AMBER / ICE / VIOLET / CRIMSON / MONO (Fn+Aa or T in menu, saved to NVS)
• Full 82-key G850 layout (base + Fn layer), host menu (long-press ESC), SIO bridge, buzzer
• ERROR rescue: after ERROR 10 just press ENTER again to auto-CLS and revive
• 6 themes, Fn+Space to cycle view (FULL 1:1 / HOST UI / FIT)

⚠️ ROM NOT INCLUDED / 不含 ROM
SHARP PC-G850 ROM is copyrighted. Dump your own ROM, name it G850.ROM and put it in the microSD root,
then long-press ESC → 1 FILES → Enter to flash it into the g850rom partition. First boot asks
"MEMORY CLEAR O.K.? (Y/N)": press Y then SPACE to enter RUN mode.

🔗 Source & docs: https://github.com/sipjjeo/cardputer-adv-g850
📦 Releases: https://github.com/sipjjeo/cardputer-adv-g850/releases
⚖️ GPL-2.0-or-later. Only for Cardputer ADV (8MB Flash). ROM is NOT included in this firmware.
```

## 三、封面文件

| 文件 | 尺寸 | 体积 | 建议用途 |
|---|---|---|---|
| `cover.png` / `cover.jpg` | 1200×800（3:2 横版） | 2.1 MB / 268 KB | **首选主封面**，元素与文字最完整 |
| `cover_square.png` / `cover_square.jpg` | 1200×1200（1:1 方版） | 3.3 MB / 464 KB | 若上传界面要求方图/会自动裁切时使用 |

封面设计：深黑电路霓虹底 + 实机同款 Cardputer ADV + 荧绿磷光 G850 屏（RUN / 3+2=5. / HUD）、大标题 `PC-G850 EMULATOR`、副标 `for M5Stack Cardputer ADV`、中文标语「把夏普口袋机塞进键盘里」、6 个主题色块（PHOSPHOR / AMBER / ICE / VIOLET / CRIMSON / MONO）、`FW 0.16` `6 THEMES` 胶囊徽章、右下角搞怪像素小蜂贴纸。

## 四、版权与合规自查

- ✅ 固件、封面、说明里都**不含任何 ROM 文件或 ROM 数据**（只是模拟器代码，ROM 分区为空，需用户自备 `G850.ROM`）
- ✅ 说明里明确写了“ROM NOT INCLUDED”与 GPL-2.0-or-later 许可，GitHub 链接可查
- ⚠️ 请勿在截图/封面/网盘里附带 `.ROM` 文件；真机 ROM 受 SHARP 版权保护
- ⚠️ 仅适配 **Cardputer ADV（StampS3A，8MB Flash，无 PSRAM）**，原版 Cardputer 未做验证