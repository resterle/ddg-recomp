# Densha de GO! Ryojohen on Linux

This Linux developer target runs the Ryojohen executable through its original CRT, WinMain and game task scheduler. The SDL renderer draws the menus, tram, trackside scenery, signals and cab instruments. Use the arrow keys to navigate menus, Enter to confirm and Escape to return.

From the repo root, with Clang and Clang++, the SDL3 headers and library, a Vulkan-capable display, and Python with the pinned Capstone dependency, run

```sh
game=/home/frankier/densha/isos/H_nonbiri
out="$HOME/.scratch/nonbiri-startup"
python3 recomp/nonbiri/startup.py "$game/nonbiri.exe" "$out"
(cd "$out" && ./nonbiri-startup "$game/nonbiri.exe" "$game")
```

For a headless run with Mesa software Vulkan, set `SDL_VIDEODRIVER=offscreen` and `SDL_AUDIODRIVER=dummy`. Set `RECOMP_SHOT_AFTER=2,8,20` to save frames after the requested wall-clock seconds under `snapshot/` in the working directory. Script keyboard presses with `RECOMP_KEYS`, for example `15000:0d,18000:28,20000:0d` for Enter, Down and Enter at the indicated game-clock milliseconds.

The builder checks the executable's SHA-256 and the runtime checks the mapped image. Generated C and the native binary belong in the scratch build directory. Supply the installation directory containing the game's assets as the second runtime argument. SDL stores user data under the TAITO/DengoRyojohen preferences directory.

## Driving

Select 入門編 for a guided run or 運転乗務 for regular service. The first railway is 伊予鉄道 (Iyo Railway). The instructor in のんびり入門 walks through a trip from JR Matsuyama Station to Ōkaidō.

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
