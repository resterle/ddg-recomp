# Ryojohen startup probe

This Linux developer target translates the startup path from the supplied Ryojohen executable. It runs the original CRT, its initializers and WinMain on the repo's runtime. The window helper creates a hidden SDL window and stores its ID in guest memory. The graphics hook checks that WinMain passed that live window ID on the guest stack and then exits. A zero exit status means the call was verified.

From the repo root, with Clang, SDL3 headers and library, and Python with the pinned Capstone dependency:

```sh
game=/home/frankier/densha/isos/H_nonbiri
out="$HOME/.scratch/nonbiri-startup"
python3 recomp/nonbiri/startup.py "$game/nonbiri.exe" "$out"
(cd "$out" && SDL_VIDEODRIVER=dummy ./nonbiri-startup "$game/nonbiri.exe" "$game")
```

The builder recognizes the SHA-256 recorded in `startup.py`. The runtime independently checks the mapped image hash. Generated C and the native binary belong in the scratch build directory. The probe uses the existing Win32 shim, default registry settings and a simulated fixed C drive. It stops before creating a graphics device or reading route assets.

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

The addresses and layout inside CGraphic::Init were checked in Ghidra and against the executable's x86 instructions. The native probe verifies the call up to the function boundary.
