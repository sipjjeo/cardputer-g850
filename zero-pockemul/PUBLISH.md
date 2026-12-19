# Application Store Publish Record

Keep this file in the application project root. Update it when package
metadata, listing copy, assets, privacy choices, or submission status changes.

Portal: <https://dev.cardputer.cc/#/upload>

## Package

- Debian package path: `zero-pockemul/build/pockemul-zero_0.8.0_arm64.deb`
- Package: `pockemul-zero`
- Version: `0.8.0`
- Architecture: `arm64`
- Size: `1195220` bytes (1.1 MB)
- SHA-256: `20a43751f7a4434708616fe4583030c6312bdca2db6d6e1af863906d06584ea6`
- Maintainer: sipjjeo <sipjjeo@users.noreply.github.com>
- APPLaunch desktop path: `/usr/share/APPLaunch/applications/pockemul-zero.desktop`
  (`Name=PockEmul Zero`, `Exec=bin/run-pockemul-zero`, `Icon=share/images/pockemul-zero.png`, `Terminal=false`)
- Executable path: `/usr/share/APPLaunch/bin/run-pockemul-zero` → `/usr/share/APPLaunch/bin/pockemul-zero`
- GitHub Release: <https://github.com/sipjjeo/cardputer-g850/releases/tag/pockemul-zero-v0.8.0>

## Source and Ownership

- Public source repository: https://github.com/sipjjeo/cardputer-g850 (branch `pockemul-zero`, app in `zero-pockemul/`)
- Expected GitHub uploader/owner: sipjjeo
- Hide uploader email: `true`
- Store metadata manifest: `zero-pockemul/app-builder.json` (`store` section)
- Author: `sipjjeo`
- License: `GPL-2.0-or-later`
- Share code: `PEMZ`
- Store permissions (all off): camera, microphone, imu, network, additional_hardware, background_service, external_display

## Listing

- Application name: PockEmul Zero (desktop `Name` and store `title`)
- One-line summary (76 characters, limit 80): `Pocket computer emulator: PC-G850V, PC-1500, PC-1600, PC-E500, X-07, PC-1211`
- Categories: `Emulators`
- Locales: `zh-CN` and `ja` title + summary in `app-builder.json`
- Description: full text in `app-builder.json` → `store.description` (machines, ROM placement, v0.8.0 pixel-exact 1:1 rendering, controls, peripherals, privacy)
- Machines in v0.8.0: SHARP PC-G850V, PC-1500, PC-1600, PC-E500/E500S, PC-1211, CANON X-07; CASIO PB-1000 is a preview only (power-on garbled)
- ROM images are not bundled; user copies own dumps into `~/.local/share/pockemul-zero/`

## Assets

- 256 x 256 source icon: `zero-pockemul/assets/pockemul-zero.png` (sha256 `70fbbfc6d47f79b7e91ac8edb61ed7df27739728e0e336fea7ae5d7acbdb837f`)
- Icon packaged in `.deb`: `/usr/share/APPLaunch/share/images/pockemul-zero.png`
- Screenshot 1 (320 x 170): `zero-pockemul/store/screenshots/01_machine_list.png` — MACHINE list, 7 PORTED
- Screenshot 2 (320 x 170): `zero-pockemul/store/screenshots/02_pc_g850v_fit_int_2x.png` — PC-G850V FIT INT 2× (MEMORY CLEAR)
- Screenshot 3 (320 x 170): `zero-pockemul/store/screenshots/03_pce500_fit_int_1x.png` — PC-E500 FIT INT 1× (`S2(CARD):NEW CARD`)
- Screenshot 4 (320 x 170): `zero-pockemul/store/screenshots/04_pc1600_wide_int_2x.png` — PC-1600 WIDE INT 2× (`CHECK A`)
- Demo video (original, HEVC, 1184×720, 86.1 s, 7440000 bytes, sha256 `a23e4ab6110873218955f60b5431de6b1818505014ad887871c4ada13a569789`):
  - <https://github.com/sipjjeo/cardputer-g850/releases/download/pockemul-zero-v0.8.0/POCKEMUL-CZ.mp4>
  - PR-comment copy: <https://github.com/sipjjeo/packages/releases/download/czdev-buffer/POCKEMUL-CZ.mp4>
- Demo video (browser-friendly H.264 transcode of the same clip, 14591728 bytes, sha256 `f8b4623be3a200d0e0dfc1d73854e4be0ef83123aed8caf2c83634dbc44d6e5b`):
  - <https://github.com/sipjjeo/cardputer-g850/releases/download/pockemul-zero-v0.8.0/POCKEMUL-CZ-h264.mp4>
  - PR-comment copy: <https://github.com/sipjjeo/packages/releases/download/czdev-buffer/POCKEMUL-CZ-h264.mp4>

## Preflight

- [x] `.deb` exists and can be parsed.
- [x] Control fields contain Package, Version, Architecture, and Maintainer.
- [x] Architecture is appropriate for the package (`arm64`).
- [x] APPLaunch `.desktop`, executable, and PNG icon exist inside the package.
- [x] `scripts/prepublish_check.py --deb build/pockemul-zero_0.8.0_arm64.deb --app-dir .` passed with no warnings/errors.
- [x] `czdev publish` preflight passed (desktop, no root systemd services, maintainer, package name, version/arch/size, new package, store metadata policy).
- [x] Listing copy, categories, share code (checked unused across all 419 published `meta.json`), and title (checked unique) reviewed.
- [x] Four clean 320 x 170 device screenshots exist (exact 320x170 RGB PNG, no bezel/desktop).
- [x] No credentials, tokens, or private server details are embedded.
- [x] The user explicitly approved external submission (this turn).

## Submission Result

- Status: `submitted — PR open, CI validate passed, awaiting maintainer review (first release requires manual merge)`
- Submitted at: 2026-12-19 (UTC+8)
- Tool: `czdev publish --deb build/pockemul-zero_0.8.0_arm64.deb` (CLI from CardputerZero-AppBuilder), PR opened with the session GitHub token after the czdev fine-grained token lacked `pull_requests=write`
- Pull request: <https://github.com/CardputerZero/packages/pull/1799>
- PR branch: `sipjjeo/packages` : `publish/pockemul-zero-0.8.0-1797693904` (head `666b252c87e941a0709552682482f96562d9bd83`), commits metadata only:
  - `pool/main/pockemul-zero/meta.json`
  - `pool/main/pockemul-zero/pockemul-zero.png`
  - `pool/main/pockemul-zero/pockemul-zero_0.8.0_arm64.deb.release.json`
  - `pool/main/pockemul-zero/screenshots/01..04*.png`
- Deb buffer asset: <https://github.com/sipjjeo/packages/releases/download/czdev-buffer/pockemul-zero_0.8.0_arm64.deb> (release `czdev-buffer`, id 482785867; keep fork and asset until the version is live)
- PR check: `validate` — success; PR mergeable, state clean
- Demo video comment: <https://github.com/CardputerZero/packages/pull/1799#issuecomment-7869636545> (comment id 7869636545, posted 2026-12-19)
- Portal message: n/a (CLI submission)
- Actions URL: n/a (PR check run on upstream `CardputerZero/packages`)
- Next: maintainer reviews the video and merges PR #1799; deployment verifies the package and publishes to `apt-pool` / APT index.