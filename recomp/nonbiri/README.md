# Ryojohen startup probe

This Linux developer target translates the startup path from the supplied Ryojohen executable. It runs the original CRT, its initializers and WinMain on the repo's runtime. The window helper stores an SDL window ID in guest memory. At CGraphic::Init the adapter checks the guest call frame, initializes the repo's SDL GPU renderer, and clears a diagnostic frame to RGB (40, 100, 156). It verifies a submission to the window swapchain and waits for GPU completion before returning success to WinMain. The translated CSound::Init creates a DirectSound device, a muted 183-byte mono buffer and three workers. A zero exit status means WinMain reached CInput::Init with the live window ID and the guest sound teardown completed.

From the repo root, with Clang and Clang++, the SDL3 headers and library, a Vulkan-capable display, and Python with the pinned Capstone dependency, run

```sh
game=/home/frankier/densha/isos/H_nonbiri
out="$HOME/.scratch/nonbiri-startup"
python3 recomp/nonbiri/startup.py "$game/nonbiri.exe" "$out"
(cd "$out" && ./nonbiri-startup "$game/nonbiri.exe" "$game")
```

For a headless run, use a private X display with Mesa's software Vulkan driver installed.

```sh
(cd "$out" && SDL_VIDEODRIVER=x11 SDL_AUDIODRIVER=dummy xvfb-run -a ./nonbiri-startup "$game/nonbiri.exe" "$game")
```

The builder recognizes the SHA-256 recorded in `startup.py`. The runtime independently checks the mapped image hash. Generated C and the native binary belong in the scratch build directory. The probe uses the existing Win32 shim, default registry settings and a simulated fixed C drive. The diagnostic runs windowed at the guest's configured resolution and stops startup on entry to input initialization. At that boundary it verifies the device, buffer and worker handles, then calls the original sound shutdown routine. Game audio playback, input handling and game-drawn frames are later milestones.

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
