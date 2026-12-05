# Rainbow Six Lockdown - PC port

An unofficial native PC port of the original Xbox version of Tom Clancy's Rainbow Six: Lockdown, made with the
[Xbox XBE Recomp](https://github.com/TGP482/XboxXBE-Recomp) tool.

> **No game files are included.** You need your own copy of the original Xbox game.

## Installing

1. Put your game in the `assets` folder: the disc image (`.iso`), or the extracted files (`default.xbe` with the
   game's folders beside it).
2. Start `R6Lockdown.exe`.

The first start builds the game code for your PC. It takes a while, once. After that the game starts straight away.

## Updating

Copy the new release over this folder. Your game in `assets`, your settings, saves and the built game code stay as
they are; the next start links the game code to the new version in a few seconds.

## Options

Everything is set in the game's own menus. An option marked with `*` takes effect after a restart.

- **Options → Video:** frame rate cap, VSync, anisotropic filtering, display mode, resolution, render scale and the
  aspect of the game's movies.
- **Options → Gameplay:** HUD display, HUD mask and HUD size.
- **Options → Controller:** stick response and stick dead zone.
- **Options → Keyboard & Mouse:** button icons (automatic, Xbox, PlayStation or keyboard), raw mouse look, mouse
  sensitivity, invert mouse, aim down sights (toggle or hold), walk key (hold or toggle), and **Key Bindings**, a
  page with every key.

The settings are kept in `settings.toml` beside the exe.

## Controls

Keyboard and mouse and controllers (Xbox, PlayStation) all work at the same time; the button icons follow whatever
you used last.

| Action | Key |
|---|---|
| Move / walk | W A S D / Shift |
| Fire / zoom | Left mouse / right mouse |
| Use item | F |
| Stance | X |
| Action (hold: move to) | Space |
| Reload (hold: rate of fire) | R |
| Switch weapon / item | 1 / 2 |
| Team (hold: orders) | G |
| Vision modes | V |
| Heartbeat sensor | Tab |
| Peek left / right | Q / E |
| Open / close door | Mouse wheel up / down |
| Pause | Esc |

In the menus: left click selects, Esc or right click goes back, C and V scroll and switch.

Keys can be changed under `[keyboard]` in `settings.toml`; the Key Bindings page shows the keys you set.

## Xbox Live

There is no Xbox Live. On the sign-in screen, press **Y** to skip it.

## If something goes wrong

- **Start `play_debug.bat`** to play with the full log on. The log is `logs\r6lockdown.log`; F3 saves the frame on
  screen to the `capture` folder. Send these along with what happened.
- **`build.bat`** builds the game code again if it broke: `build.bat` relinks it (seconds), `build.bat clean` builds
  all of it from your game files again.

## Requirements

- Windows 10 or 11, 64-bit
- A GPU with Direct3D 12

## Credits

Built on Xbox XBE Recomp. The third-party software included and its licences are listed in `THIRD_PARTY.txt`.
Rainbow Six: Lockdown is a trademark of Ubisoft; this project is not affiliated with Ubisoft or Microsoft.
