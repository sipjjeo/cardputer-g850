# Application Store Publish Record

Keep this file in the application project root. Update it when package
metadata, listing copy, assets, privacy choices, or submission status changes.

Portal: <https://dev.cardputer.cc/#/upload>

## Package

- Debian package path: `zero/g850zero_0.1.0+m5stack7_arm64.deb` (also `zero/build/g850zero_0.1.0+m5stack7_arm64.deb` on build VM)
- Package: `g850zero`
- Version: `0.1.0+m5stack7`
- Architecture: `arm64`
- Maintainer: sipjjeo <sipjjeo@users.noreply.github.com>
- APPLaunch desktop path: `/usr/share/APPLaunch/applications/g850zero.desktop`
- Executable path: `/usr/share/APPLaunch/bin/run-g850zero` → `/usr/share/APPLaunch/bin/g850zero`

## Source and Ownership

- Public source repository: https://github.com/sipjjeo/cardputer-adv-g850 (Zero port in `zero/`)
- Expected GitHub uploader/owner: sipjjeo
- Hide uploader email: `true`

## Listing

- Application name: PC-G850
- One-line summary (maximum 80 characters): SHARP PC-G850 emulator for Cardputer Zero (320x170, themes, full menu)
- Description: Native fbdev+evdev port of the PC-G850(Z80) pocket computer emulator. 1:1 320x170 UI with plastic finish, LCD scanlines, 6 themes, 8-page menu (ROM/THEME/DISPLAY/KEYMAP/SPEED/AUDIO/SYSTEM/ABOUT), full 82-key G850 keymap via Sym/Fn/Alt/Ctrl layers. ROM image not included; user supplies a 16KB-aligned PC-G850 ROM.
- Categories (maximum 6): Emulator, Retro, Tools

## Assets

- 256 x 256 source icon: `zero/assets/g850zero.png`
- Icon packaged in `.deb`: `/usr/share/APPLaunch/share/images/g850zero.png`
- Screenshot 1 (320 x 170): TODO
- Screenshot 2 (320 x 170): TODO
- Screenshot 3 (320 x 170): TODO
- Screenshot 4 (320 x 170): TODO
- Optional screenshot 5 (portal supports up to 6): TODO
- Optional screenshot 6 (portal supports up to 6): TODO

## Preflight

- [x] `.deb` exists and can be parsed.
- [x] Control fields contain Package, Version, Architecture, and Maintainer.
- [x] Architecture is appropriate for the package (`arm64`).
- [x] APPLaunch `.desktop`, executable, and PNG icon exist inside the package.
- [ ] Package name ownership and update version are valid.
- [ ] Listing copy and categories have been reviewed.
- [ ] Four clean 320 x 170 baseline screenshots exist.
- [x] No credentials, tokens, or private server details are embedded.
- [ ] The user explicitly approved external submission.

## Submission Result

- Status: `not submitted`
- Submitted at: TODO
- Portal message: TODO
- Actions URL: TODO
- Tracking or pull-request URL: TODO

