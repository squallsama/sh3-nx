<div align=center>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/logo.png">
  <img src="docs/logo-dark.png" alt="Silent Hill 3" width="70%">
</picture>

</div>
<h1 align=center>Silent Hill 3 — Nintendo Switch 2 port</h1>

<p align=center><a href="README_RU.md">Русский</a> · <b>English</b></p>

<p align=center><b>v0.07-switch2</b></p>

A fork of [cutarev/sh3-nx](https://github.com/cutarev/sh3-nx), the native Nintendo Switch port of the PC version
of **Silent Hill 3** by **cutarev**, brought to the **Nintendo Switch 2** by **squallsama**. It runs as homebrew
under [kaiHEN](https://github.com/ouncebrew), with OpenGL from OunceVK, and adds 60 FPS gameplay, the FMVs,
higher resolutions and anisotropic filtering (see [Switch 2 port](#switch-2-port-v006-switch2)). Everything
else, from the recompiled game to the Windows layer and the launcher, is cutarev's work, described below as in
the original repository.

The original port is made the same way as [sh2-nx](https://github.com/cutarev/sh2-nx).

It's not an emulator. The game's x86 executable is statically recompiled to C ahead of time and the C is compiled
for the Switch's ARM64 CPU. The Windows layer the game expects (Direct3D 8, DirectSound, DirectInput, kernel32...)
is reimplemented on top of SDL2 and OpenGL.

> [!NOTE]
> No game files are included. You need your own copy of the PC game; the NRO from
> [Releases](https://github.com/squallsama/sh3-nx/releases), or one you build yourself
> ([Building the NRO](#building-the-nro)), runs it.

## Features

- **Native code**: every function of `sh3.exe` runs as ARM64 code; no emulator, no Wine.
- **Launcher**: Play and Options before the game; Options changes `sh3.ini` on the console. Its menus are in
  English or Russian (Options > Menu language).
- **Widescreen**: 16:9 at 1280x720 by default, 1920x1080 for docked play, or the original 4:3
  (ThirteenAG's WidescreenFix, ported). The camera widens in gameplay, cutscenes keep their framing without the
  letterbox, and menus and HUD stay in a centered 4:3 area.
- **Controller**: Nintendo's layout (A confirms, B cancels), remappable in Options > Button Config.
- **Shader cache**: shaders are compiled once and kept on the SD card, so areas only stutter the first time.
- Also builds for Linux (x86-64), which is where most of the debugging happens.

## Switch 2 port (v0.07-switch2)

Built with [libounce](https://pkg.ouncebrew.org) for kaiHEN on the Switch 2; tested on a Switch 2 with kaiHEN
and the Russian New Edition data. The Switch 1 build is not tested in this fork: for the Switch 1 use
[cutarev/sh3-nx](https://github.com/cutarev/sh3-nx).

- **Switch 2 runtime**: OpenGL from OunceVK (Zink over NVK) through libounce's `Switch2.cmake` toolchain. kaiHEN
  ends the process on the memory mapping calls, so the guest memory is one block of heap memory, whose size is
  found by trying (up to 2 GB, leaving room for the GPU driver). The timer reads `cntpct_el0`.
- **The 3D scene at up to 4 times its resolution**: the game draws its whole scene into a 512x512 render target
  and stretches it over the screen, so it looked like a 512-pixel image at any resolution. Its render targets are
  now drawn 2, 3 or 4 times bigger (Options > Scene resolution; by default x3, 1536x1536, at 1080p and x4,
  2048x2048, at 1440p), while the game still sees their original size.
- **60 FPS in gameplay**, flashlight and shadows included: the frame time of FusionFix (ThirteenAG) outside the
  cutscenes, a frame limiter, and a faster draw path (only changed uniforms are uploaded, a GL state cache, one
  sampler object per state), with profile-guided optimization (`pgo/`). The cutscenes keep whole ticks but are
  paced by the port's limiter too, a steady 60 where the game's own wait ran at 59. Options > Frame rate sets 30
  instead (`fpscap=30`), the game moving two ticks a frame as on the PS2.
- **FMVs**: the `data/movie/*.000` files are decrypted with the game's own cipher and played with FFmpeg,
  letterboxed, with their sound through the game's mixer. Any button skips a movie. The opening
  (`data/movie/op.000`), which the PC release never played (its slot points at `data/arc.000`), plays at start-up.
- **Logos and credits** stay in the 4:3 area instead of being stretched (as in FusionFix).
- **Resolution `auto`** (the default): 2560x1440 docked, downscaled to the TV, which works as supersampling,
  and 1920x1080 in handheld mode. 4K is in the list too.
- **Anisotropic filtering** (x16 by default) and **VSync off** by default; the frame limiter keeps the pace.
- **MSAA** for the back buffer (Options > Anti-aliasing (UI), off by default): it only reaches the interface,
  since the scene arrives as one textured quad.
- **Sound** is mixed at 48 kHz with interpolation, so effects and ambience no longer sound grainy.
- **Frame rate counter** (`fps=1`), and with `log=1` a line a second with the time the game code, the
  Windows layer and the GPU take.
- Two hot shadow volume functions and D3DX's vector transform and matrix multiply (32 and 10 million calls in a
  profiled run) run as native code, in the original order of operations, instead of recompiled x87 code.
- **Replacement files**: a file of the game's archives is read from `replace/` next to the NRO when it is there
  (`replace/data/pic/...` as the game names it, or just `replace/<file name>`), at any size, for texture, model,
  text and sound mods without rebuilding the archives.
- **Text language and voice for Silent Hill 3 New Edition** (Options > Text language and Voice): New Edition
  installs its variants side by side and switches them by renaming, the game reading only the `.000` archives and
  `data/sound/demo_rfs/`. The port opens the other variants in their place when they are there: English text
  (`data/msg/msg.002`) and textures (`bg*`, `chr*`, `pic`, `tex` `.001`), the English voices of 2003
  (`data/sound/demo_afs/`) or of the 2012 HD Collection (`demo_nfs/`) with their voiced movies. A game without them
  is unchanged.
- **Fixes from [Silent Hill 3 PC Fix](https://community.pcgamingwiki.com/files/file/1331-silent-hill-3-pc-fix-by-steam006/)**
  by Steam006 (2.9.0), done the port's way: the English text fixes (Wish House, typos, a missing line in the
  sewer), applied only where a file has the original English bytes; the hospital storeroom at the game's own 30 FPS,
  which its effects and sounds were timed for; finer fog (`fog=`); the Silent Hill 2 easter eggs (`sh2eggs=`); the
  low health warning as a small cube (`lowhealthcube=`); a sharper status screen.

## v0.06

- **Launcher**: after a warning screen, Play and Options come before the game, with the game's own menu sounds.
  Options sets the resolution (720p, 1080p or the original 4:3) and the game threads, and writes them to `sh3.ini`
  (see [Settings](#settings)).
- Pause menu: the black box behind it is gone, so the game stays visible behind the menu text.
- Pause menu: Save and Load were greyed out when the game was paused during a fade-in (back from the save screen,
  after a load or a door) until the menu was reopened.
- Fixed large triangles drawn over the car windows in the cutscene after the Missionary fight
  ([#6](https://github.com/cutarev/sh3-nx/pull/6), by [Ligux01](https://github.com/Ligux01)): where two paths
  joined, the recompiler read the zero flag back from a register that had been overwritten since, so some
  triangles got the wrong winding. It now uses the saved flag, with regression tests in the lifter.

## v0.05

- ZL and ZR swapped to match sh2-nx: ZL is the search view, ZR readies the weapon (see [Controls](#controls)).

## v0.04

- Controls laid out as in sh2-nx: L / R strafe, ZL is the search view, ZR readies the weapon (see
  [Controls](#controls)).
- Fixed a crash breaking the white rubble wall with the silencer in the construction site (a callback that was
  only partly recompiled; nine others like it fixed too).

## v0.03

- Better crash logs: `sh3-crash.log` lists the last calls of the thread that crashed (they were mixed from every
  thread), and with `log=1` in `sh3.ini`, `sh3.log` names any file the game fails to open.
- Fixed a crash entering the area past the Hazel Street station stairs (a monster callback that was never
  recompiled; another one like it fixed too).

## v0.02

- Heather's hair in the real-time cutscenes was drawn as solid blocks
  ([#1](https://github.com/cutarev/sh3-nx/issues/1)): the alpha of the game's paletted (P8) textures was dropped
  when they were expanded for OpenGL. The palette's alpha is now honored, and palettes are handled as Direct3D 8
  does (numbers up to 65535, a texture expanded again when its palette changes).

## v0.01

The first release: from the title screen into the game, with New Game, the opening, gameplay, the pause menu,
inventory, options and Button Config.

Known issues:

- The FMVs (`data/movie/*.000`, played through DirectShow on PC) are skipped.
- After the cutscene in the Office Building bathroom the screen can stay black: press a button to continue.
- The Konami and KCET logos and the credits are stretched on a wide screen.
- Little tested past the first areas: if it crashes, `sh3-crash.log` next to the NRO says where (please attach it
  to an issue).

## How to install

1. Install Silent Hill 3 on your PC. The port is built for the `sh3.exe` of 3,338,240 bytes, SHA-1
   `aa2aca6dba19bf510c9c2e92eefdc15e98266581`.
2. Copy to the SD card, with the card (or its folder) mounted on the PC:

   ```sh
   .venv/bin/python tools/make_sd.py /path/to/sd      # from a clone of this repository
   ```

   or by hand. Your `sh3-nx` folder should look like this:

   ```text
   /switch/sh3-nx/
     sh3-nx.nro       (from Releases)
     sh3.exe          (from your PC install)
     data/            (from your PC install, about 5 GB)
     savedata/        (an empty folder: saves and settings go here)
     sh3.ini          (optional, see Settings)
   ```

3. Launch it from the homebrew menu in **title takeover** mode (hold **R** while starting an installed game). Not
   from the album: applet mode does not give homebrew enough memory. On the Switch 2, start hbmenu through
   kaiHEN.

Saves, settings and the shader cache are written next to the NRO.

> [!CAUTION]
> The first time you enter an area its shaders are compiled, so **it can stutter for a moment**. They are kept in
> `sh3-progs.bin` and later visits are smooth.

## Controls

<div align="center">

| Switch | Xbox (PC) | Action |
| --- | --- | --- |
| A | A | Action, confirm |
| B | B | Flashlight, cancel |
| Y | X | Dash |
| X | Y | Map |
| L / R | LB / RB | Strafe left / right |
| ZL | LT | Search view |
| ZR | RT | Ready weapon |
| + | Start | Inventory |
| − | Back | Pause, skip |
| Left stick, d-pad | Left stick, d-pad | Move |
| Right stick | Right stick | Camera |
| L stick click | LS | Supplies |
| R stick click | RS | Zoom |

</div>

Laid out as in sh2-nx; change them in Options > Button Config. A `savedata/key.ini` saved by an older version keeps
its old layout: delete it to get this one. With a keyboard on PC: W A S D and Q E
to move and turn, Space for action, Return / Escape to confirm / cancel.

## Settings

`sh3.ini`, next to the NRO (every line is optional); the launcher's Options screen sets `ui`, `resolution`, `lang`,
`voice`, `cores`, `fpscap`, `fps`, `rtscale`, `msaa`, `aniso` and `vsync`:

| Setting | Effect |
| --- | --- |
| `ui=ru` | the launcher's menus in Russian; `en` (the default) in English |
| `resolution=auto` | the default: 2560x1440 docked, 1920x1080 in handheld mode. Or a size: `1280x720`, `1920x1080`, `2560x1440`, `3840x2160`, `960x720` or `640x480` for the original 4:3 |
| `rtscale=auto` | the scene's render targets drawn `2`, `3` or `4` times bigger, or `1` for the original 512x512; `auto` (the default) is x2 at 720p, x3 at 1080p and x4 at 1440p and above |
| `lang=ru` | `en` for New Edition's English text and textures; `ru` (the default) keeps what is installed |
| `voice=ru` | `en2003` or `en2012` for New Edition's English voices; `ru` (the default) keeps what is installed |
| `fog=170` | the fog's complexity as Silent Hill 3 PC Fix sets it (lower is finer); `0` keeps the game's |
| `sh2eggs=1` | the Silent Hill 2 easter eggs; `0` turns them off |
| `rumble=300` | rumble strength in percent of what the game asks (0 turns it off); the rumble goes straight to the controller through hid |
| `lowhealthcube=1` | the low health warning as a small cube; `0` keeps the game's icon |
| `aniso=16` | anisotropic filtering, `16` (the default), `8`, `4` or `0` for off |
| `msaa=0` | MSAA samples for the back buffer (the interface): `0` (the default), `2`, `4` or `8` |
| `vsync=0` | the default; `1` waits for the display's refresh |
| `fpscap=30` | 30 frames a second, each moving the game by two ticks as on the PS2 (saves battery); `60` is the default |
| `fps=1` | show the frame rate in a corner |
| `framerate=native` | the game's own frame pacing everywhere, without the variable frame time |
| `glthread=0` | turn off Mesa's GL thread |
| `cores=1` | every game thread on one core, a fallback if the audio misbehaves |
| `log=1` | write `sh3.log` next to the NRO, for bug reports (off by default: it costs an SD card write per line). Crashes always go to `sh3-crash.log` |
| `trace=1` | with `log=1`, log every Windows call the game makes (very slow) |

## Building the NRO

You need the game (step 1 of [How to install](#how-to-install)): the code generator reads `sh3.exe`, applies the
widescreen patches to it and recompiles it.

Requirements: Python 3, CMake, Ninja, and for the Switch build podman (or a local devkitPro install with devkitA64,
libnx, switch-sdl2 and switch-mesa). For the Linux build, the SDL2 development files.

```sh
git clone https://github.com/cutarev/sh3-nx && cd sh3-nx
python3 -m venv .venv && .venv/bin/pip install -r requirements.txt
ln -s "/path/to/Silent Hill 3" game     # the folder holding sh3.exe and data/
tools/regen.sh                          # recompiles game/sh3.exe into src/recomp/gen (~5 min)

tools/build-switch.sh                   # -> build/switch/sh3-nx.nro (devkitPro's container under podman)
tools/build-switch-local.sh             # the same with a local devkitPro install

cmake -S . -B build/linux -G Ninja && cmake --build build/linux    # Linux build
build/linux/sh3 game
```

### Switch 2

Needs a devkitPro install with devkitA64, the portlibs `switch-sdl2`, `switch-mesa` and `switch-ffmpeg`, and
libounce and OunceVK from [pkg.ouncebrew.org](https://pkg.ouncebrew.org) in the same tree. After
`tools/regen.sh`:

```sh
export DEVKITPRO=/opt/devkitpro
ulimit -s unlimited       # GCC can crash on the largest generated files otherwise
cmake -S . -B build/switch2 -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/libounce/cmake/Switch2.cmake -DSH3_PGO=USE
cmake --build build/switch2 -j 6     # -> build/switch2/sh3-nx.nro
```

`-DSH3_PGO=USE` uses the profile in `pgo/` (recorded with `-DSH3_PGO=GEN`, which saves it to
`sdmc:/switch/sh3-nx/pgo/` while you play). Leave it out for a plain build.

## How it works

- **The game's code is translated, not emulated.** `tools/regen.sh` wraps the PE as an XBE for
  [xboxrecomp](https://github.com/sp00nznet/xboxrecomp) (patched for these ports), which turns every function into C.
  `tools/seeds.py` finds the functions only data refers to, `tools/fix_functions.py` repairs the ones the
  disassembler cut short, and `tools/observed_seeds.txt` lists those found at run time.
- **Widescreen.** ThirteenAG's fix patches the running game; here its code changes are byte patches applied to the
  exe before recompiling (`tools/patch_exe.py`, each site checked against the original bytes) and hand-written
  functions in `src/game/sh3.c`.
- **The Windows layer.** Direct3D 8 runs on OpenGL with the shaders translated to GLSL (`src/d3d8`), DirectSound is
  a software mixer on SDL audio, DirectInput goes through SDL, and kernel32, user32 and winmm are in `src/win32`.
  `src/runtime` holds the guest memory, threads and the Linux/Horizon layer.

## Debugging aids (Linux)

| Variable | Effect |
| --- | --- |
| `SH3_KEYS="22:Return,30:Down+2"` | scripted key presses (seconds, key, optional hold); the window is hidden and the real keyboard ignored |
| `SH3_SHOW=1` | keep the window visible during a scripted run |
| `SH3_SHOT=dir`, `SH3_SHOT_EVERY=n` | dump frames as PPM (`tools/ppm2png.py`) |
| `SH3_STATS=1` | frame rate and guest heap |
| `SH3_TRACE=1` | log every bridged Windows call |
| `SH3_PEEK=va,...` / `SH3_POKE=frame:va=value` | log guest dwords every 60 frames / write one |
| `SH3_COVER=frame` / `-frame` | with a tracing build (`TRACE=$PWD/build/disasm/functions.json tools/regen.sh --recomp-only`), log the functions that run after that frame |
| `SH3_ORACLE=va,n` | differential test of one function against Unicorn (`tools/oracle.py`) |

A build with `-DRECOMP_ABI_CHECK` logs every call that returns with `esp`, `ebx`, `esi` or `edi` changed, on the
Switch too (`log=1`). `tools/fuzz.py` checks the lifter's instruction semantics against Unicorn.

## Credits

- **[cutarev](https://github.com/cutarev)**: [sh3-nx](https://github.com/cutarev/sh3-nx), the Switch port this
  fork is built on.
- **[squallsama](https://github.com/squallsama)**: the Switch 2 port.
- **[ouncebrew](https://github.com/ouncebrew)**: kaiHEN, libounce and OunceVK.
- **[FFmpeg](https://ffmpeg.org)** (devkitPro's switch-ffmpeg): the FMV decoder.
- **FusionFix** by ThirteenAG: the variable frame time and the logo fix, ported.
- **[Silent Hill 3 PC Fix](https://community.pcgamingwiki.com/files/file/1331-silent-hill-3-pc-fix-by-steam006/)**
  by Steam006: the fixes listed in [Switch 2 port](#switch-2-port-v006-switch2), ported.
- **Silent Hill 3 New Edition** by Cheshire28 and its contributors: the language and voice variants the launcher
  switches between.
- **Konami and Team Silent**: creators of Silent Hill 3. This is an unofficial, fan-made port with no affiliation.
- **[WidescreenFixesPack](https://github.com/ThirteenAG/WidescreenFixesPack)** by ThirteenAG (MIT): the widescreen
  fix.
- **[sh2-nx](https://github.com/cutarev/sh2-nx)**: the runtime this port starts from.
- **[xboxrecomp](https://github.com/sp00nznet/xboxrecomp)** by sp00nznet: the x86 to C lifter.
- **nfsmw-nx**, the Need for Speed: Most Wanted Switch port, for the Horizon guest-memory technique.
- **[devkitPro](https://devkitpro.org) and [switchbrew](https://github.com/switchbrew/libnx)**, SDL2, Mesa.
- **DejaVu Sans Mono**: the Cyrillic letters of the launcher's font.

## Legal

Silent Hill is a trademark of Konami. This project is not affiliated with Konami. This repository contains no assets
or program code from the original game; users must provide their own copy. Running homebrew requires custom firmware.
The Switch 2 NRO links FFmpeg statically; its source and build scripts are those of devkitPro's `switch-ffmpeg`.
