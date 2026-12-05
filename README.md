<h1 align="center">R6 Lockdown PC</h1>

<p align="center">
  An unofficial native PC port of the original Xbox <b>Tom Clancy's Rainbow Six: Lockdown</b>,<br>
  built by static recompilation with <a href="https://github.com/TGP482/XboxXBE-Recomp">Xbox XBE Recomp</a>.
</p>

<p align="center">
  <a href="../../releases/latest"><img alt="Download" src="https://img.shields.io/github/v/release/DRPC87/R6Lockdown-Xbox2PC?label=download&style=for-the-badge"></a>
  <img alt="Windows" src="https://img.shields.io/badge/Windows-10%20%7C%2011-0078D6?style=for-the-badge">
  <img alt="Direct3D 12" src="https://img.shields.io/badge/Direct3D-12-555?style=for-the-badge">
</p>

<p align="center">
  <img src="docs/screenshots/mission.png" width="49%"> <img src="docs/screenshots/key_bindings.png" width="49%">
</p>

> [!IMPORTANT]
> **No game files are included.** This project contains no code, art, audio or data from the game.
> You need your own copy of the original Xbox disc; the port builds itself from it on your PC.

---

## Features

**Widescreen and modern displays**
- Native 16:9 (and any resolution), with the HUD and menus kept in proportion
- Frame rate cap, VSync, anisotropic filtering, render scale, borderless / fullscreen
- The game's movies in their original 4:3, stretched or cropped

**Keyboard and mouse**
- Raw mouse look with adjustable sensitivity and invert
- Aim down sights and walk on hold or toggle
- Full menu control: click to select, Esc / right click to go back
- A **Key Bindings** page in the game's own style, showing your keys

**Controllers**
- Xbox and PlayStation controllers, with matching button icons
- Icons swap instantly to whatever you used last: Xbox, PlayStation or keyboard
- Adjustable stick response and dead zone

**Quality of life**
- Every option lives in the game's own Options menus
- HUD size and HUD mask settings
- Xbox Live sign-in can be skipped with **Y**

## Getting started

1. Download the latest release and extract it anywhere.
2. Put your game in the `assets` folder: the disc image (`.iso`) or its extracted files.
3. Start `R6Lockdown.exe`.

The first start builds the game code for your PC. It takes a while, once; after that the game starts straight away.

**Updating:** extract the new release over the old one. Your saves, settings and the built game code are kept, and
the next start takes only a few seconds to link the new version.

## Controls

| Action | Keyboard / mouse | Controller |
|---|---|---|
| Move / walk | W A S D / Shift | Left stick |
| Look | Mouse | Right stick |
| Fire / zoom | Left / right mouse | RT / right stick click |
| Use item | F | LT |
| Stance | X | Left stick click |
| Action (hold: move to) | Space | A |
| Reload (hold: rate of fire) | R | X |
| Switch weapon / item | 1 / 2 | B / Y |
| Team (hold: orders) | G | Black |
| Vision modes | V | White |
| Heartbeat sensor | Tab | Back |
| Peek left / right | Q / E | D-pad left / right |
| Open / close door | Wheel up / down | D-pad up / down |
| Pause | Esc | Start |

Keys can be changed in `settings.toml`; the Key Bindings page follows them.

## Saves

Saves and profiles are kept beside the exe in `hdd\E\UDATA\55530048\`. Copy that folder to back them up.

## Reporting a bug

Start the game with `play_debug.bat`, reproduce the problem, then open an issue with:
- what happened and what you expected,
- `logs\r6lockdown.log`,
- a screenshot, and if asked, the frame capture from F3 (saved in `capture\`).

## Building from source

<details>
<summary>Requirements and steps</summary>

- Windows 10/11, Visual Studio 2022 with the C++ workload, CMake and Ninja
- The Xbox XBE Recomp SDK
- Your own copy of the game in `assets`

```powershell
git clone https://github.com/DRPC87/R6Lockdown-Xbox2PC
cd R6Lockdown-Xbox2PC
.\build.bat          # builds the port and the game code
.\make_release.bat   # lays out a release folder (default C:\R6Lockdown)
```

</details>

## Known issues

- Night vision: while badly hurt, the weapon's sight sits slightly off the centre dot (also on the original game).
- There is no Xbox Live or System Link play. No plans to support it.
- Aim down sights toggle/hold may keep behaving like the previous setting after it's changed.

## Credits

- [TGP482](https://github.com/TGP482) for Xbox XBE Recomp
- Third-party software and its licences are listed in `THIRD_PARTY.txt`
- The keyboard and mouse pictures are public domain drawings (Wikimedia Commons, FreeSVG)

## Legal

This is a fan project for preservation and play on modern hardware. It is not affiliated with, endorsed by or
sponsored by Ubisoft or Microsoft. Tom Clancy's Rainbow Six and Rainbow Six: Lockdown are trademarks of Ubisoft
Entertainment. Xbox is a trademark of Microsoft. No copyrighted game content is distributed with this project;
please don't open issues or pull requests that include game files.
