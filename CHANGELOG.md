# Changelog

All notable changes to TT3 VR are listed here.

## [Unreleased] - 72 Hz Virtual Desktop sweet-spot defaults & Static/Free arms

### Changed
- Default settings now match the tested **72 Hz Virtual Desktop sweet spot** (`TargetRefreshHz=72`, `RenderScale=1.00`, `Foveated=off`, `AutoQuality=0`, `FXAA=1`, `Sharpen=0.45`, `BikeSmoothing=1`, `WorldScale=0.40`, `IPDScale=2.00`, `FovMultiplier=0.98`, `SeatOffsetForward=-0.06`, Helmet View recommended).
- Main VR menu **Arms** toggle switches cleanly between **Static** (default: game hands on handlebars, standard gamepad) and **Free movement** (1:1 Touch controller hands + IK arms visible in all views, grab the bars to steer while keeping stick/trigger controls active).
- Short-click **L3** cycles camera view (`RB`), hold **L3** opens the in-game Map (`BACK`), and **L3+R3** opens the VR menu.

### Added
- **Calibrate arms** on the main VR menu (shown while Arms = Free movement): stretch both arms straight out in front and hold both triggers for 0.5 s. The mod measures shoulder-to-wrist distance from shoulders estimated from the headset, sets the arm length (upper arm / forearm stay in the 28:26 split) and shoulder width, saves them to TT3VR.ini (ArmLengthCalibrated=1), and confirms with a haptic pulse and "Arms calibrated". Hold both triggers again to redo, B to cancel or finish. The older hand-span auto estimate is now only used when arms were never calibrated manually.


## [0.4.0-arms] - detachable arms and grabbable handlebars

### Added
- Visible arms: leather forearm and upper arm from estimated shoulders (from the headset pose) to each hand, using two-bone IK with elbows out and down. `ArmsVisible=1`.
- `ArmMode=free|snap` (default `free`): free hands follow the Touch controllers; `snap` keeps the old snap-to-bars behaviour.
- Grabbable handlebars (`GrabBars=0`, off by default): squeeze grip near a virtual grip to hold the bar. While both hands hold, steering comes from the hand positions; letting go returns to stick steering. Optional right-hand twist throttle (`GrabTwistThrottle=0`).
- `GrabGripMode=hold|toggle` (default `toggle`): hold = squeeze grabs and releasing lets go; toggle = one squeeze grabs, the next releases. Debounced, with a haptic tick on grab and release.
- Grab-ready haptic: one soft pulse when a free hand enters a grip's grab radius, once per entry with hysteresis (`GrabReadyHaptic=1`, `GrabReadyStrength=0.25`).
- While grab is on, the grips are used for grabbing and the rear brake moves to `GrabRearBrake` (default X).
- Twist-forward braking (`TwistBrake=1`): while `GrabTwistThrottle=1` and both hands hold the bars, rolling the right wrist forward past the closed-throttle neutral (6° dead zone, full brake after a further 25°, lightly smoothed) applies the front brake through the left trigger, combined with the trigger using max(). Shares the twist throttle's calibrated neutral, and the twist never outputs throttle and brake together. `TwistBrakeStrength=1.00`, `TwistBrakeCurve=1.00`. VR menu entries **TWIST FORWARD = BRAKE** and **TWIST BRAKE STRENGTH** sit next to Grab Twist Throttle.
- Arm fit settings: `ShoulderWidth`, `ShoulderDrop`, `ShoulderBack`, `ArmLengthScale` (also auto-scaled from the hand span at Recenter & Calibrate), `GrabRadius`, `GrabSteerSensitivity`, `GrabSteerRangeDeg`. All in the VR menu.

## [0.4.0] - 2026-12-23

First packaged beta release.

### Added
- Same-frame stereo (`StereoMode=dual`): both eyes are drawn every frame, which removes alternating-eye ghosting. `afr` remains as a fallback.
- Native per-eye render resolution with `RenderScale`, plus single-pass FXAA and AMD CAS sharpening in the VR output.
- Quest 3 Touch controller support through a virtual XInput pad, with rumble sent to the controllers.
- Automatic switching between the flat cinema screen (menus, main menu level, pause, map) and stereo VR (riding in helmet view).
- In-game VR settings and calibration menu (F8 or L3+R3).
- Stereo depth (`IPDScale`), FOV multiplier and seat offsets.
- Optional lean-to-turn and virtual handlebar steering with twist throttle.
- OpenXR init retries and recovery when the headset isn't ready at launch.
- GPU/CPU performance telemetry in `TT3VR.log`.
- TT3 VR Launcher: finds the game through Steam, installs, updates and removes the mod with a `version.dll` backup, graphics presets (Performance / Balanced / Ultra Sharp), common settings, and launch through Steam.
- NSIS installer (`TT3VR-Setup.exe`) and portable zip.
- GitHub Actions build and release workflow.
- Foveated rendering with NVIDIA Variable Rate Shading (NVAPI): `[Foveated] Foveated=off|low|medium|high` (default medium) and `FoveatedInnerRadius`. Peripheral tiles are shaded at a lower rate to save GPU time while the centre stays sharp. Falls back safely if NVAPI VRS isn't available.
- HUD on the dash: the 2D HUD is captured offscreen and shown as its own quad. `[HUD] HudMode=dash|floating|game` (default dash), plus `HudDistance`, `HudSize` and `HudHeight`. Falls back to the in-eye game HUD if capture fails.
- Visible 3D hands: `[Hands] HandsVisible` (default 1) and `HandsSnapToBars` (default 1, hands snap to the handlebar grips).
- Comfort options: `[Comfort] HorizonLock` (0-1, keeps the horizon level when leaning), `VignetteStrength` (speed vignette) and `CameraShakeScale` (default 0.85).
- Richer telemetry-driven rumble: `[Haptics] EngineStrength`, `KerbStrength`, `SlipStrength` and `LandingStrength`.
- Scrollable in-game VR menu with entries for all of the above.
- Launcher presets now also set foveated rendering: Performance `Foveated=high`, Balanced `Foveated=medium`, Ultra Sharp `Foveated=low`.

### Fixed
- sRGB double-gamma washout.
- F9 could turn off the stereo projection and cause a double image. It's now debug-only.
- Auto-switch detection of riding and of menu levels.
- Dual stereo could fail to engage because the active swapchain was not recorded and the render-loop check compared the wrong view pointer. Both fixed.

## Earlier development builds
- 0.1.x: head-tracking and per-eye camera offset feasibility tests.
- 0.2.x: native OpenXR + DX11 alternate-frame VR.
- 0.3.x: hotkeys, cinema quad for 2D screens, focus handling, native VR resolution and sharpening.
