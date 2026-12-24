# Changelog

All notable changes to TT3 VR are listed here.

## [0.4.0] - 2026-12-24

First packaged beta release.

### Added
- **Same-frame dual-eye stereo (`StereoMode=dual`)**: both eyes are drawn every frame with safe post-Pass 0 flushing and `LockContext` synchronisation, removing alternating-eye ghosting. `afr` remains available as a fallback.
- **Native per-eye render resolution** with `RenderScale` (default `1.00`), AMD FidelityFX CAS sharpening (`Sharpen=0.45`), persistent game FXAA (`GameAntiAliasing=FXAA`, mod `FXAA=0`), and sRGB gamma fix.
- **72 Hz Virtual Desktop sweet-spot defaults**: `TargetRefreshHz=72`, `RenderScale=1.00`, `Foveated=off`, `AutoQuality=0`, `GameAntiAliasing=FXAA`, `FXAA=0`, `Sharpen=0.45`, `BikeSmoothing=1`, `WorldScale=0.40`, `IPDScale=2.00`, `FovMultiplier=0.98`, `SeatOffsetForward=-0.06`, Helmet View recommended.
- **Two arm modes**:
  - **Static** (default): game hands on handlebars, standard Touch controller gamepad input.
  - **Free movement**: 1:1 Touch controller hands with procedural finger animation (grip, trigger, thumb/index capacitive touch), two-bone IK leather arms, optional grabbable handlebars (`GrabBars`, hold or toggle grip with grab-ready haptics), optional right-wrist twist throttle and twist-forward braking.
- **Guided Arm Calibration** (`Calibrate arms` in Free movement mode): animated side-profile demo figure with front-view inset showing arms straight forward; hold both triggers for 0.5 s to measure and save arm length and shoulder width (`ArmLengthCalibrated=1`).
- **Quest 3 Touch controller support** via virtual XInput pad with telemetry-driven haptics (engine, kerb, slip, landing).
- **L3 quick controls**: short-click L3 cycles camera view (`RB`), hold L3 (0.6 s) opens the in-game Map (`BACK`), and L3+R3 opens the VR menu.
- **Automatic 2D Cinema / Stereo VR switching** between menus/pause/map and riding, plus proper stereo rendering for third-person camera views.
- **Simplified 2-page in-game VR menu** (F8 or L3+R3) with per-item descriptions; Left stick scrolls only, Right stick or A changes values, B goes back/closes.
- **Comfort options**: bike smoothing (`BikeSmoothing=1`), horizon lock, speed vignette, and camera shake scale.
- **OpenXR init retries & disconnect recovery** when the headset isn't ready at launch or reconnects mid-session.
- **TT3 VR Launcher, NSIS installer (`TT3VR-Setup.exe`), and portable zip** with automatic Steam detection, `version.dll` backup/restore, graphics presets, and GitHub Actions release workflow.
- **Opt-in verbose logging** (`[VR] VerboseLog=0`): keeps startup, state transitions, errors, and periodic FPS/GPU timings while silencing noisy per-2s `[detect] tick` and `[sync]` lines unless enabled.

### Fixed
- sRGB double-gamma washout and intro/menu double-image issues.
- Matrix double-transpose bug that hid Free movement arms.
- Game FXAA resetting to Off on `DeviceReset` (now persistently re-asserted to `GameAntiAliasing`).
- `AutoQuality` mutating `RenderScale` in `TT3VR.ini` (now uses a runtime-only override).
- Third-person camera modes showing doubled images instead of proper stereo 3D.
- Grab-bars input inadvertently activating in Static arm mode when `GrabBars=1` was left in an older ini.
- Launcher Balanced preset setting mod `FXAA=1` (double-blur) and outdated UI fallback defaults.
- Version string mismatch in `CMakeLists.txt` (now `0.4.0` everywhere).

## Earlier development builds
- 0.1.x: head-tracking and per-eye camera offset feasibility tests.
- 0.2.x: native OpenXR + DX11 alternate-frame VR.
- 0.3.x: hotkeys, cinema quad for 2D screens, focus handling, native VR resolution and sharpening.
