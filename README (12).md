# BT Balance (untested, v0.1.0)

Left/right balance for Bluetooth audio on a Switch running Atmosphere.

## Build (no PC toolchain needed)
1. Create a GitHub repository and upload everything here, including the `.github` folder.
2. Open the Actions tab and run "build".
3. Download the `bt-balance-sdcard` artifact.

## Install
1. Back up your SD card.
2. Disable or remove MissionControl if installed: both intercept `btdrv`, and they cannot run together.
3. Copy the artifact's contents to the SD card root and reboot.
4. Needs an overlay loader (Ultrahand or Tesla).

## First test
Set balance to +100, connect Bluetooth earbuds and play a game.
- Left side silent: it works.
- Overlay says "Not yet": the audio never passed through the module. A likely reason is that
  the system opened `btdrv` before the module started. Report this; it needs a different approach.

## Remove
Delete `atmosphere/contents/010000000000BA1A` and `switch/.overlays/bt-balance.ovl`, then reboot.

Volume is only ever lowered on one side, never boosted. License: GPL-2.0.
