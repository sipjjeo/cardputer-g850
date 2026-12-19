# Application Store Publish Record

Keep this file in the application project root. Update it when package
metadata, listing copy, assets, privacy choices, or submission status changes.

Portal: <https://dev.cardputer.cc/#/upload>

## Package

- Debian package path: `zero-pockemul/build/pockemul-zero_0.2.0_arm64.deb`
- Package: `pockemul-zero`
- Version: `0.2.0`
- Architecture: `arm64`
- Maintainer: sipjjeo <sipjjeo@users.noreply.github.com>
- APPLaunch desktop path: `/usr/share/APPLaunch/applications/pockemul-zero.desktop`
- Executable path: `/usr/share/APPLaunch/bin/run-pockemul-zero` → `/usr/share/APPLaunch/bin/pockemul-zero`

## Source and Ownership

- Public source repository: https://github.com/sipjjeo/cardputer-g850 (branch `pockemul-zero`, app in `zero-pockemul/`)
- Expected GitHub uploader/owner: sipjjeo
- Hide uploader email: `true`

## Listing

- Application name: PockEmul G850V
- One-line summary (maximum 80 characters): PockEmul's SHARP PC-G850V core ported to Cardputer Zero (fbdev+evdev)
- Description: Native aarch64 port of PockEmul's SHARP PC-G850V machine core (ports, memory banking, SED1560 LCD controller, keyboard matrix, interrupts) onto the Cardputer Zero 320x170 fbdev UI shell with 6 themes, 9-page menu, full 82-key layered keymap, virtual CE-126P printer (paper view) and CE-152 cassette (16 kHz WAV tape record/play). ROM image not included; user supplies a 16KB-aligned PC-G850V ROM.
- Categories (maximum 6): Emulator, Retro, Tools

## Assets

- 256 x 256 source icon: `zero-pockemul/assets/pockemul-zero.png`
- Icon packaged in `.deb`: `/usr/share/APPLaunch/share/images/pockemul-zero.png`
- Screenshot 1 (320 x 170): `zero-pockemul/docs/screenshots/device/dev_1_boot.png`
- Screenshot 2 (320 x 170): `zero-pockemul/docs/screenshots/device/dev_3_print_1plus2.png`
- Screenshot 3 (320 x 170): `zero-pockemul/docs/screenshots/device/dev_4_menu_root.png`
- Screenshot 4 (320 x 170): `zero-pockemul/docs/screenshots/device/dev_2_basic_ready.png`

## Preflight

- [x] `.deb` exists and can be parsed.
- [x] Control fields contain Package, Version, Architecture, and Maintainer.
- [x] Architecture is appropriate for the package (`arm64`).
- [x] APPLaunch `.desktop`, executable, and PNG icon exist inside the package.
- [ ] Package name ownership and update version are valid.
- [ ] Listing copy and categories have been reviewed.
- [x] Four clean 320 x 170 baseline screenshots exist.
- [x] No credentials, tokens, or private server details are embedded.
- [ ] The user explicitly approved external submission.

## Submission Result

- Status: `not submitted`
- Submitted at: TODO
- Portal message: TODO
- Actions URL: TODO
- Tracking or pull-request URL: TODO