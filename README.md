# TT3 VR: native VR mod for TT Isle of Man: Ride on the Edge 3

TT3 VR (`TT3VR.asi`) is an open-source, native DirectX 11 + OpenXR VR mod for **TT Isle of Man: Ride on the Edge 3** (Steam app 1924170). The game runs on KT Racing's own engine, so general-purpose injectors such as UEVR do not apply. The mod renders the game in stereo 3D with full 6DOF head tracking, adds Quest 3 Touch controller support with rumble, and switches between a flat "cinema" screen for menus and stereo VR for riding on its own.

> **Beta (v0.4.0).** Expect rough edges. Please report problems with your `TT3VR.log` attached (it sits next to `TT3.exe`).

## Features

- **Native stereo VR**: per-eye asymmetric OpenXR projection, 6DOF head rotation and position, and a helmet shell that moves with your head so it doesn't clip into view.
- **Recommended target**: **72 Hz in Virtual Desktop** — locks 72 FPS at 100% native resolution (`RenderScale=1.00`, `Foveated=off`, `StereoMode=dual`, Helmet View recommended).
- **Two arm modes**: **Static** (default: game hands on handlebars, pure gamepad) or **Free movement** (1:1 Touch controller hands & IK arms, grab the bars to steer).
- **L3 quick controls**: Short-click L3 cycles camera view; hold L3 opens the in-game Map; L3+R3 opens the VR menu.
- **Same-frame stereo**: both eyes are drawn every frame (`StereoMode=dual`), so there's no alternating-eye ghosting. An alternate-frame fallback (`afr`) is available.
- **Native per-eye render resolution**: the game renders at the headset's recommended per-eye size (2688x2880 on Quest 3) multiplied by `RenderScale`, instead of a stretched 16:9 backbuffer.
- **Sharpness**: AMD FidelityFX CAS sharpening in the VR output, optional single-pass FXAA, a 1:1 blit when the sizes match, and a fix for the sRGB double-gamma washout.
- **Automatic 2D/VR switching**: menus, the main menu level, pause and the in-game map show on a flat cinema screen. When you start riding in helmet view, it switches to stereo VR and recenters. No hotkeys are needed.
- **Quest 3 Touch controllers**: mapped to a virtual XInput pad, with rumble sent to the controllers.
- **Immersive steering (optional)**: lean-to-turn and virtual handlebars (the roll angle between your hands), with adjustable range, expo curve and smoothing, plus optional twist throttle.
- **In-game VR menu** (F8 or L3+R3): stereo mode, auto switch, stereo depth, FOV multiplier, seat position, world scale, rumble, steering options, FXAA, sharpening, render scale, and recenter/calibrate.
- **Adjustable comfort**: stereo depth (`IPDScale`), FOV/zoom (`FovMultiplier`) and seat offsets to set how close you sit to the windscreen.
- **Foveated rendering**: NVIDIA Variable Rate Shading (`[Foveated] Foveated=off|low|medium|high`), which shades the edges of the view at a lower rate to save GPU time.
- **HUD on the dash**: the HUD is shown as its own quad on the dash or floating in front of you (`[HUD] HudMode=dash|floating|game`).
- **Visible hands**: 3D hands on the handlebars (`[Hands] HandsVisible`, `HandsSnapToBars`).
- **Comfort options**: horizon lock, speed vignette and camera shake scale (`[Comfort]`).
- **Richer rumble**: engine, kerb, slip and landing effects driven by game telemetry (`[Haptics]`).
- **Launcher**: finds TT3 through Steam, installs, updates or removes the mod (backing up an existing `version.dll`), offers Performance / Balanced / Ultra Sharp presets, edits common settings, and launches the game through Steam.
- Works alongside ReShade (`dxgi.dll`).

## Requirements

- Windows 10/11 64-bit and **TT Isle of Man: Ride on the Edge 3** on Steam.
- A PC VR headset connected through an **OpenXR** runtime:
  - Meta Quest via **Virtual Desktop** (set VDXR as the OpenXR runtime in the Virtual Desktop Streamer), **Quest Link** (Oculus/Meta OpenXR runtime), or **Steam Link**
  - **SteamVR** OpenXR runtime (Index, Vive, WMR via SteamVR, Pimax, etc.)
- A GPU with headroom for stereo rendering. Same-frame stereo renders the scene twice per frame.

## Install

### Option A: Setup (recommended)
1. Download `TT3VR-Setup.exe` from Releases and run it. It installs per user into `%LOCALAPPDATA%\Programs\TT3VR` and adds a **TT3 VR Launcher** shortcut.
2. Open the launcher. It finds the TT3 folder automatically. If it doesn't, click **Browse** and pick the folder that contains `TT3.exe`.
3. Click **Install / Update mod**, then **Launch TT3 via Steam**.

### Option B: Portable zip
1. Download and extract `TT3VR-vX.Y.Z-portable.zip`.
2. Run `TT3VR-Launcher.exe` and click **Install / Update mod**.

   Or install manually: copy everything in `payload\` (`version.dll`, `TT3VR.asi`, `openxr_loader.dll`, `TT3VR.ini`) into the folder with `TT3.exe`. If that folder already has a `version.dll`, back it up first.

The mod files in the game folder are:

| File | What it is |
| --- | --- |
| `version.dll` | Ultimate ASI Loader, which loads `TT3VR.asi` |
| `TT3VR.asi` | the VR mod |
| `openxr_loader.dll` | Khronos OpenXR loader |
| `TT3VR.ini` | settings (created with defaults on first run) |

No game files are modified or included. Updating keeps your existing `TT3VR.ini`.

### Uninstall
Use **Uninstall mod** in the launcher, or uninstall "TT3 VR (launcher)" from Windows Settings and choose to remove the mod from the game folder as well. A `version.dll` that was there before is restored from `version.dll.tt3vr-bak`.

## First launch

1. Put the headset on and start streaming or the runtime **first**: Virtual Desktop streaming, SteamVR, or Link.
2. Launch TT3 from inside the headset (Steam library in VR) or from the launcher.
3. Don't press any keys. Menus appear on a flat cinema screen. Use the left stick to move and **A** / **B** to select and go back.
4. Start a ride in helmet (first-person) view. Within about half a second it switches to stereo VR and recenters.
5. Pausing or opening the map drops back to the flat screen. Resuming goes back to VR.

## Controls

### Quest 3 Touch (default mapping)
| Touch input | Game action |
| --- | --- |
| Right trigger | Accelerate |
| Left trigger | Front brake |
| Left stick | Steer / menu navigation |
| Left grip | Rear brake (LB) |
| Right grip | RB |
| A / B / X / Y | A / B / X / Y (A = select, B = back) |
| Left menu button | Pause (Start) |
| Left stick click | Back / view |
| **L3 + R3 (both stick clicks)** | Open / close the VR settings menu |
| Right stick | Right stick |

Buttons can be remapped in `TT3VR.ini` `[Controller]` (`MapA`, `MapLeftGrip`, ...; values `A, B, X, Y, LB, RB, START, BACK, L3, R3, DPAD_*`, `NONE`). Rumble strength is `HapticsIntensity` (0 = off).

### Detachable arms and grabbable handlebars

Turn on **GRAB BARS WITH GRIP** in the VR menu (or `GrabBars=1` under `[Arms]` in `TT3VR.ini`).

- The gloved hands and leather arms follow your Touch controllers freely. Look down and move your arms around.
- Move a hand to its handlebar grip. A short soft pulse tells you it is close enough to grab (`GrabReadyHaptic`, `GrabReadyStrength`).
- Squeeze the grip to grab. The hand attaches to the bar.
  - **Toggle** (default, `GrabGripMode=toggle`): squeeze once to grab and keep holding without squeezing; squeeze again to let go.
  - **Hold** (`GrabGripMode=hold`): keep the grip squeezed to hold; release it to let go.
  - Each grab and release gives a short tick.
- With both hands on the bars, turn the bars with your hands to steer. The left stick no longer steers while both hands hold. With fewer than two hands on the bars, steering is back to the left stick.
- While grab is on, both grips are used for grabbing, so the **rear brake moves to X** by default (`GrabRearBrake`, can be Y, A, B, L3, R3 or NONE). Front brake stays on the left trigger and throttle on the right trigger.
- `ArmMode=snap` puts the hands back on the bars automatically, as before.
- **Twist forward to brake**: with `GrabTwistThrottle=1` and both hands on the bars, rolling the right wrist forward past the closed-throttle point applies the front brake (same as the left trigger). A small dead zone past neutral (`TwistBrakeDeadzoneDeg`, 6°) avoids accidental braking, then the brake rises to full over `TwistBrakeRangeDeg` (25°) with light smoothing. It is combined with the left trigger using the stronger of the two, and the twist can never give throttle and brake at the same time. It uses the same neutral wrist angle as twist throttle, captured at Recenter & Calibrate. Toggle it with **TWIST FORWARD = BRAKE** in the VR menu (`TwistBrake=1`); `TwistBrakeStrength` caps the output and `TwistBrakeCurve` (>1 = softer initial bite) shapes it.

| `[Arms]` key | Default | Meaning |
| --- | --- | --- |
| `ArmsVisible` | 1 | Draw arms |
| `ArmMode` | free | free / snap |
| `GrabBars` | 0 | Enable grabbing |
| `GrabGripMode` | toggle | toggle / hold |
| `GrabRadius` | 0.15 | Grab distance in metres |
| `GrabSteerSensitivity` | 1.00 | Hand steering strength |
| `GrabSteerRangeDeg` | 30.0 | Bar turn for full lock |
| `GrabTwistThrottle` | 0 | Right wrist twist adds throttle while holding |
| `TwistBrake` | 1 | Roll right wrist forward past closed throttle to brake (needs GrabTwistThrottle and both hands holding) |
| `TwistBrakeDeadzoneDeg` | 6.0 | Forward twist past neutral before braking starts |
| `TwistBrakeRangeDeg` | 25.0 | Further forward twist from 0 to full brake |
| `TwistBrakeStrength` | 1.00 | Maximum twist brake output (0..1) |
| `TwistBrakeCurve` | 1.00 | 1.0 = linear, >1.0 = softer initial bite |
| `GrabRearBrake` | X | Rear brake button while grab is on |
| `GrabReadyHaptic` | 1 | Soft pulse near a grip |
| `GrabReadyStrength` | 0.25 | Strength of that pulse |
| `ShoulderWidth / ShoulderDrop / ShoulderBack` | 0.38 / 0.22 / 0.08 | Shoulder position in metres |
| `ArmLengthScale` | 1.00 | Arm length multiplier |

### Keyboard hotkeys
| Key | Action |
| --- | --- |
| **F8** (or L3+R3) | Open / close the in-game VR settings and calibration menu |
| **F10** | Recenter the VR view and calibrate the neutral lean / handlebar pose |
| **F11** | Temporary override between the flat cinema screen and stereo VR. A second press, or the next menu/ride change, hands control back to auto-switching |
| F9 | Debug projection toggle, disabled by default (`AllowProjectionToggle=0`) so it can't break stereo |

Hotkeys can be changed in `TT3VR.ini` (`MenuToggleKeyVK`, `RecenterKeyVK`, `TrackingToggleKeyVK`, virtual-key codes in hex).

## Recommended settings

**In game (Options > Graphics):**
- Window mode: **Borderless Windowed** (required for the native VR resolution)
- VSync: **Off**. Set the FPS / refresh option to your headset refresh rate or higher
- Anti-aliasing: the game's FXAA is fine. Keep the mod's own **FXAA off** (`FXAA=0`) if the game's FXAA is on, to avoid double blur
- **Motion blur off**, **depth of field off**, **TAA off**. Temporal effects smear in stereo
- Camera: helmet / first-person view for riding in VR
- If performance is short: turn off Mirrors Reflection and SSR first, then lower Shadow Quality and SSAO

**Mod (`TT3VR.ini` or launcher presets):**

| Preset | RenderScale | Sharpen | FXAA | StereoMode | Foveated |
| --- | --- | --- | --- | --- | --- |
| Performance | 0.75 | 0.50 | 0 | dual | high |
| Balanced (default) | 1.00 | 0.60 | 0 | dual | medium |
| Ultra Sharp | 1.25 | 0.75 | 0 | dual | low |

Other useful keys:
- `IPDScale`: stereo depth (1.0 = natural, default 1.25 = deeper 3D)
- `FovMultiplier`: 0.65 to 1.35. Above 1.0 gives a wider view and makes the windscreen feel further away
- `SeatOffsetForward` / `SeatOffsetUp` / `SeatOffsetRight`: metres. Default forward is -0.08 (8 cm back from the windscreen)
- `[Steering] HandlebarMode`, `LeanToTurn`: off by default. Turn them on in the VR menu, hold a neutral riding pose and choose **Recenter & Calibrate**

**Virtual Desktop streaming quality** affects sharpness a lot. In the Virtual Desktop Streamer, use the highest quality your Wi-Fi can handle, the AV1 (10-bit) codec if available, a high bitrate, and enable sharpening.

## Troubleshooting

**The headset isn't detected / the game shows flat on the desktop and nothing is in VR.**
If the game starts before the headset is ready, the runtime reports "headset not detected". Start Virtual Desktop streaming (or SteamVR/Link) first, then launch TT3 from inside the headset. The mod retries every 2 seconds and recovers when the headset appears. Check `TT3VR.log` for OpenXR errors, and make sure an OpenXR runtime is set: `HKLM\SOFTWARE\Khronos\OpenXR\1\ActiveRuntime`. The launcher warns if it's missing.

**Double image.**
- Make sure you're in helmet view and actually riding. Menus should be flat.
- A double or stretched image in menus means the flat cinema screen isn't being used. Press **F11** once to switch.
- Don't enable `AllowProjectionToggle`. With it on, F9 can turn off the stereo projection.
- If inputs or views look doubled because Virtual Desktop also passes the controllers to the game as a gamepad, turn on **Override Real Gamepad** in the VR menu (`[Controller] OverrideRealPad=1`).

**Menus or the map appear in stereo.**
Auto-switching should drop to the flat screen for menus, pause and the map. Press F11 to force the flat screen. If it keeps happening, send `TT3VR.log`, which records what the detection sees (`[detect]` lines).

**Can't control the game / image is huge and close.**
The game window may not have focus. The mod refocuses it when the VR session gets focus. Click the game window on the desktop, or press F10.

**Performance is low or the image stutters.**
- Use the Performance preset (`RenderScale=0.75`).
- Close overlays and other GPU-heavy apps.
- Turn off Mirrors Reflection / SSR and lower shadows.
- `TT3VR.log` records `[perf]` GPU/CPU timings that show what's limiting it.

**The image is soft or pixelated.**
- Use Borderless Windowed so the native VR resolution can be applied.
- Try `RenderScale=1.00` or `1.25`, and raise `Sharpen` to 0.7-0.8.
- Turn off TAA, motion blur and depth of field.
- Raise the Virtual Desktop quality and bitrate.

**ReShade / DLSS add-ons.**
ReShade's `dxgi.dll` can stay. Upscaling or "neural" add-ons can soften the image or cost frames in VR. If the image looks odd, test with them disabled.

## Configuration reference
All settings live in `TT3VR.ini` next to `TT3.exe`, in the sections `[VR]`, `[Controller]` and `[Steering]`. Every key is documented by comments in the default file. The in-game VR menu writes the same file when you choose **Save to TT3VR.ini**. Close the game before editing the file or using the launcher, because the mod may rewrite it on exit.

## Building
```bash
# mod (Linux cross-compile with mingw-w64)
cmake -S . -B build-mingw -DCMAKE_TOOLCHAIN_FILE=toolchain-mingw64.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build-mingw

# launcher + installer + portable zip (needs mingw-w64, cmake, ninja, nsis, zip, python3)
scripts/build-release.sh 0.4.0
```
The launcher is in `launcher/` (native Win32 C++). The NSIS script is in `installer/`. GitHub Actions builds everything on Ubuntu and attaches the files to a release when a `v*` tag is pushed.

## Credits
- **itsloopyo**: [tt-isle-of-man-ride-on-the-edge-3-headtracking](https://github.com/itsloopyo/tt-isle-of-man-ride-on-the-edge-3-headtracking) (MIT). Engine offsets, PE fingerprinting, camera hooks and helmet-carry math.
- **ThirteenAG**: [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader) (MIT), bundled as `version.dll`.
- **Khronos Group**: [OpenXR SDK](https://github.com/KhronosGroup/OpenXR-SDK) headers and loader (Apache-2.0), bundled as `openxr_loader.dll`.
- **Tsuda Kageyu**: [MinHook](https://github.com/TsudaKageyu/minhook) (BSD 2-Clause).
- AMD FidelityFX CAS sharpening algorithm (MIT).
- TT Isle of Man: Ride on the Edge 3 is developed by KT Racing and published by Nacon. This mod is unofficial and not affiliated with them.

See `THIRD-PARTY-NOTICES.md` and the `licenses/` folder in the release packages.

## License
MIT License. See [LICENSE](LICENSE).
