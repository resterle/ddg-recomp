# Densha de GO! Ryojohen

Use the PC installation containing `nonbiri.exe` and `cddata`. The translator checks the SHA-256 of the supported executable (`152b579d32e8ea829e786b6e971ed7a7959c50aca847c0a48be2ac6820a2cf0a`). The runtime verifies the mapped image. Leave the game files in place after building.

## Play

Open `nonbiri_recomp`, select the game folder, adjust settings and press Start. The release builds compile the game locally on the first launch and cache the result. Personal builds already contain translated code. Keep those binaries and archives private.

- Pass a folder as the first argument to preselect it. Use `--settings` or hold Shift on startup for the launcher, or `--play` for direct launch. A second path or `DENGO_RYOJOHEN_EXE` can select a separate executable. Pass `w` or `W` for one windowed session.
- Settings and saves use SDL’s `TAITO/DengoRyojohen` preferences directory. On Linux this defaults to `~/.local/share/TAITO/DengoRyojohen`. The memory card lives under `AppData/TAITO/nonbiri/` inside that directory. If the new card is absent, the game copies the older card from `TAITO/nonbiri/` and keeps the original. Set `RECOMP_PREF_DIR` to isolate a test profile or `DENGO_RYOJOHEN_DIR` to supply a game folder.
- F10 or Y opens the in-game settings. Changes to draw distance and the frame cap apply immediately. Resolution changes apply on restart. F11 or Alt+Enter toggles fullscreen. F12 or R3 saves a BMP under `snapshot/` in the working directory.
- The simulation runs at 60 Hz. In `graphics.ini`, `maxfps` caps drawing at 30, 20 or 15 (0 allows 60). `frameskip` limits consecutive skipped draws when running late. `drawdistance = auto` adjusts scenery range between `ddmin` and `ddmax` (default maximum 1.0) using measured load and the `ddload` target. Use a number for a fixed distance, or `original` for the game's own 0.44 and 0.50 presets. The OpenGL renderer offers an FPS counter and asynchronous DMA with `threaded = 1`. Set `RECOMP_ASYNC_DMA=0` to disable the DMA worker for troubleshooting.

## Build and test

For a personal Linux build, install Make, Clang, SDL3 development files, pkg-config and the Python dependencies from [requirements.txt](../requirements.txt). From the repository root run

```sh
game=/path/to/H_nonbiri
out="$HOME/.scratch/nonbiri"
python3 recomp/nonbiri/build.py "$game/nonbiri.exe" "$out"
"$out/nonbiri_recomp" "$game" --settings
```

Add `--renderer gl` to the Python command for OpenGL ES 3 instead of SDL GPU on Vulkan. This produces `nonbiri_recomp_gl`. The compatibility wrapper `startup.py` retains the original `nonbiri-startup EXE FOLDER` command.

For the regular package builds, the Docker wrapper and new builder kits recognize the filename `nonbiri.exe`. For example, run `./docker-build.sh desktop "$game/nonbiri.exe"` or replace `desktop` with `handheld`. The latter produces `ddg-recomp-nonbiri-arm64.zip`. Put both the executable and the cddata folder in `ddg-recomp-nonbiri/gamedata/` on the device.

To use the platform scripts directly, first run `RECOMP_GAME=nonbiri NONBIRI_EXE="$game/nonbiri.exe" python3 recomp/build_game.py`. Then run `GAME=nonbiri sh recomp/linux/build-desktop.sh` or `GAME=nonbiri sh recomp/windows/build-cross.sh`. The three desktop `build-release.sh` scripts also accept `GAME=nonbiri` and build without an executable. Their packages contain the first-run translator.

For a profile-guided ARM64 build, generate the game code as above, then run `GAME=nonbiri DENGO_RYOJOHEN_DIR="$game" recomp/linux/pgo.sh` with ARM64 Docker support. It trains on scripted tutorial input and writes `recomp/linux/nonbiri.profdata`. ARM64 builds and new handheld kits use the profile when present. The build scripts accept `PGO_MODE=off` to disable it.

Linux x86-64 has been tested with Vulkan and OpenGL, including a local LLVM first-run build on Vulkan. Windows, macOS, handheld performance and the standalone release packages still need verification. Mode and route coverage is partial. All 178 imports resolve. Some Windows calls on paths replaced by SDL return failure if reached. Unseen indirect calls can still require new translation roots.

Run `python3 recomp/nonbiri/smoke.py BINARY "$game"` with an offscreen-capable driver to exercise startup, settings, snapshots and shutdown in an isolated profile. Add `--drive` to check that the tram moves during the tutorial, or `--legacy-card FILE` to test migration on a copy of a save.

For longer headless runs use `SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy`. `RECOMP_SHOT_AFTER=2,8,20` captures frames at simulation seconds. `RECOMP_KEYS=15000:0d,18000:28,20000:0d` sends Enter, Down and Enter at the given simulation milliseconds. `RECOMP_EXIT_AFTER` uses simulation seconds.

Set `RECOMP_TRACE_PAD=1` for controls and speed, `RECOMP_TRACE_TICKS=1` for timing, `RECOMP_TRACE_TICKSEQ=2` for per-tick frames, limiter calls and consecutive skips, or `RECOMP_TRACE_STATS=1` for DMA and GS counters every 120 frames. `RECOMP_TRACE_DD`, `RECOMP_TRACE_PRESENT`, `RECOMP_TRACE_VIEWPORT` and `RECOMP_TRACE_TEX` enable individual traces. `RECOMP_SHOT_TRACE` logs graphics commands at capture time. `RECOMP_GPUTEX=4:0` compares texture handle 0 at four seconds on Vulkan.

## Driving

Select 入門編 for a guided run or 運転乗務 for regular service. The first railway is 伊予鉄道 (Iyo Railway). The instructor in のんびり入門 walks through a trip from JR Matsuyama Station to Ōkaidō.

On a gamepad, use the D-pad or left stick for arrows, A or Start for Enter, B or Back for Escape and X for the horn. The shoulders operate the two doors and the triggers send V and C for camera control. Start+Back exits.

With the default Keyboard A layout, Q and W operate the doors. Close both when prompted and wait for the cab indicator to light. Hold Left to release brake pressure, then tap Down to add one power notch at a time. Tap Up to reduce power. Hold Right to apply the brake and release the key to hold the pressure. Enter announces the next stop, Space sounds the horn and V changes the view.

The regular のんびり運転 service from JR松山駅前 (JR Matsuyama Station) to 道後温泉 (Dōgo Onsen) has been driven end to end on Linux. An accelerated keyboard-input run reached all twelve arrivals, opened the doors at the terminus, displayed the overall evaluation and returned to the title screen. The six-stop guided run to 大街道 (Ōkaidō) reached ALL ROUND CLEAR.

The host skips DirectShow movies, including the clips requested after the last stop.

## Startup addresses

| Guest address | Role |
| --- | --- |
| `0x4929b7` | PE entry point. The CRT calls WinMain at `0x492a92`. |
| `0x406db0` | WinMain. It loads general, graphics and input settings, checks the installation and creates the main window. |
| `0x401cc0` | Graphics settings loader. Windowed mode, width and height live at `0x4b2118`, `0x4b2120` and `0x4b2124`. |
| `0x4069f0` | Window helper. On success it records the instance at `0x4b3bc8` and the window handle at `0x4b3bcc`. |
| `0x406e7d` | WinMain calls graphics initialization with one 32-bit HWND. It pops four argument bytes at `0x406e82` and tests EAX for success. |
| `0x401e90` | CGraphic::Init. The original code uses global graphics state. Its first loop clears the pointer at offset 0 and sets the palette at offset 20 to `0x4000` for 16,384 texture slots of 24 bytes starting at `0x5a5b98`. |
| `0x401eb6` | Calls Direct3DCreate8 with SDK version 220. The interface pointer goes to `0x605b9c`. |
| `0x402149` | Calls CreateDevice with the supplied window, presentation parameters at `0x585780` and the device output at `0x605ba0`. |
| `0x406eda` | On graphics success WinMain reloads the HWND from `0x4b3bcc`, passes it to CSound::Init at `0x4088c0` and resumes at `0x406edf` on return. |
| `0x4088c0` | CSound::Init creates the device at `0x6065ac` and buffer at `0x6065b0`. The workers at `0x408f70`, `0x408fe0` and `0x4090d0` are indirect translation roots. |
| `0x4053e0` | CInput::Init receives the HWND from WinMain, with return address `0x406f18`. |
| `0x408c50` | CSound::Term posts WM_QUIT, waits for the workers and releases the buffer and device. |

The translated instructions between the graphics and sound calls read the HWND and test EAX. The adapter initializes the guest texture slot pointers and palette sentinels and records S_OK at `0x6077d0`. The SDL renderer owns the GPU objects. Later translated callers that access the original Direct3D interfaces or other graphics state will need their own adapters. For example, the texture lookup at `0x403566` reads the pointer at slot offset 0, and the palette check at `0x403734` reads offset 20.
