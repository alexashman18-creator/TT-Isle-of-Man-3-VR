# Changelog

All notable changes to TT3 VR are listed here.

## [Unreleased]

## [Unreleased]

### Fixed
- **Tracked Arms Wrist Orientation, Reach, Grip-Camera & Throttle Fixes**:
  - Replaced the coarse 90-degree hand-bone axis snap with an exact continuous orthonormal basis (`B^T = R_ctrl_rest^T * R_bar_in_cam`) so neutral Touch grips produce neutral in-line wrists and 3-DOF pitch/yaw/roll follow 1:1 on both hands; added `HandRotOffsetL` / `HandRotOffsetR` (`pitch,yaw,roll` deg) INI tweak keys; fixed `IKSimple2BonesSolver::Solve` bone matching for PlayAll's `SK_Hand_L` / `SK_Hand_R` so 3-DOF wrist tracking, capacitive thumb lift, and visible right-hand throttle wrist flick all run.
  - Stopped multiplying `hand_from_head` by `WorldScale` (e.g. `0.40`) so low `WorldScale` never shrinks arm reach to 40%, and updated Arm Calibration to map measured real shoulder-to-wrist reach directly onto the ~0.64 m in-game handlebar reach.
  - Suppressed `MapLeftGrip` (`LB` = Rear Brake) and `MapRightGrip` (`RB` = Change Camera) while riding in `ArmMode=ingame_tracked` with `GrabBars=1` (moving Rear Brake to `GrabRearBrake`, default `X`), fixing gripping switching out of Helmet Cam into no-bike Bumper Cam and fixing Left Grip holding Rear Brake while trying to accelerate.
  - Upgraded optional Twist Throttle to gimbal-lock-free quaternion roll around the bike's `+X` axis from the grab-time pose, with live `[ik_arms] TwistThrottle` logging.

### Added
- **Direct 1:1 Handlebar Yaw Steering**: upgraded handlebar steering (`ComputeHandlebarRollDeg`) to combine real horizontal motorcycle handlebar yaw (pushing left hand forward / pulling right hand back in the XZ plane) with frontal roll, allowing full-lock front-wheel steering alongside lean-to-turn while keeping gripping hands locked to the bike's turning handlebars.
- **Optional Twist Throttle & Visible Right-Hand Wrist Flick**: added an optional `TWIST THROTTLE` toggle right under `ARMS` in the VR menu (`HandlebarTwistThrottle=0` shipped OFF by default, never auto-enabled by the ARMS link, shown as `N/A` when `ArmMode=ingame`). When enabled in `ArmMode=ingame_tracked` while gripping the right bar, rolling the right wrist back relative to its grab-time neutral angle drives throttle (merged with right trigger so trigger still works) and visibly twists the real gloved right hand and fingers around the handlebar grip axis in real time.
- **Realistic Hand Articulation (3-DOF Wrist, Capacitive Thumb Lift & Index Point)**: hooks `IKSimple2BonesSolver::Solve` (RVA `0x00A1A380`) to verify/enforce full 3-DOF Touch wrist rotation and directly articulate the rider's `Thumb1..3` bones from Quest 3 capacitive thumb touch (~60 ms blend: touching thumbstick/A/B/X/Y/thumbrest = curled down, lifted = thumbs-up); adds 3-state index pointing via `/input/trigger/touch` (off = point, touching = slight curl, pulling = full curl). Only active off the bars in `ingame_tracked`; gripping the bars keeps the game's pose 100% authoritative.
- **ARMS link to steering**: switching ARMS to In-Game Tracked in the VR menu also turns on Lean-to-Turn and Handlebar steering; switching back to In-Game (On Bars) turns both off. This happens once, at the moment of switching, so either setting can still be changed by hand afterwards and is saved.
- **More responsive handlebar and lean steering**: smaller deadzones, a lower full-lock angle, a gentler curve and a short time-constant filter. New ini keys `LeanRangeDeg`, `LeanCurve` and `LeanSmoothing`; the tuned values are logged at startup.

### Added
- **In-Game Tracked Rider Arms (`ArmMode=ingame_tracked`)**: hooks TT3's native PlayAll `IKHand::UpdateTarget` (RVA `0x002BB1F0`) to drive the real motorcyclist `arms_only` mesh (gloves and leather sleeves) via the engine's built-in 2-bone IK solver from your Quest 3 Touch controllers in first-person Helmet and Cockpit views (Player 0 only; full body and other riders unaffected).
- **Real-bar Grip-to-Bars & Finger IK Detach**: when `GrabBars=1`, reaching within `GrabRadius` of the actual 3D handlebar grip triggers the grab-ready haptic pulse and squeezing Grip (Hold or Toggle mode) smoothly blends your gloved hand onto the game's animated bar pose; releasing smoothly detaches both the hand and finger IK weights from the levers.
- **Fixed Hand-Bone Orientation & Palm Offset**: replaces bar-relative delta rotation with a fixed canonical bone-axis basis derived once per hand (`det = +1`, mirrored left/right) plus a 7.5 cm wrist-to-palm offset so gloved palms sit naturally at the Touch controller grips.
- **Analog Finger Curl (`IKLeftIndex..IKRightPinky`)**: hands open by default off the bars; analog Grip curls Middle/Ring/Pinky (and lightly Index) and analog Trigger curls Index, while gripping the bars restores the game's exact lever pose and finger IK weights untouched (~95 ms snap blend, forgiving grab radius).
- **Auto Arm Calibration Prompt & Removal of Simple VR Boxes**: switching to `IN-GAME TRACKED` (or first launch in that mode without a saved calibration) automatically opens the arm-length calibration prompt; Simple VR Boxes mode and `VrHandsRenderer` drawing path are removed entirely.

## [0.4.8] - 2026-12-27

### Fixed
- **Third-person stereo doubling**: in the chase camera the game reset the projection to its own flat, symmetric projection inside the deferred render loop, so both eyes were drawn without the per-eye OpenXR offset. The mod now hooks `ViewTransform::SetProjection` and re-checks the projection right before `RenderGBuffer`, so each eye keeps its own OpenXR projection in third person.

### Kept from v0.4.7
- The v0.4.7 startup crash / cinema mode fix (v0.4.5 `IDXGISwapChain::Present` startup hook).
- Shipped defaults: arms on bars (`ArmMode=ingame`), `HandlebarTwistThrottle=0`, neutral calibration, 72 Hz, RenderScale 1.00, Sharpen 0.25. Recommended Virtual Desktop codec: **H.264+ (400-500 Mbps)**.

### Known issue
- With tracked arms (`ArmMode=ingame_tracked`), the right hand can spin when it is off the bars. A fix is in progress. Gripping the bars is not affected, and arms on bars (the default) is not affected.

## [0.4.7] - 2026-12-26

### Fixed
- **Startup crash / cinema mode fix (v0.4.6 regression)**: restored the proven v0.4.5 `IDXGISwapChain::Present` startup hook. In v0.4.6, the new DXGI factory hook called `CreateDXGIFactory1` with the wrong signature, causing an access violation on startup that left the game in flat cinema mode or crashed.

### Kept from v0.4.6
- Independent ARMS / steering settings (only auto-linked if not set manually), launcher presets change only listed keys, VR menu presets no longer change AA, launcher `Config.json` fix respects `GameAntiAliasing`, every `TT3VR.ini` key has a description, launcher Performance 0.95 button and 0.25 sharpen fallback, one-time `Config.json` backup with restore on uninstall, direct AA reapply (`GameAaBounce=1` for old method), right-hand twist deadzone hysteresis, 3-frame return to dual stereo after menus, and third-person camera restore with `[stereo3p]` diagnostics.
- Visual defaults unchanged: RenderScale 1.00, Sharpen 0.25, 72 Hz, AutoQuality 0, arms on bars by default (`ArmMode=ingame`). Recommended Virtual Desktop codec: **H.264+ (400-500 Mbps)**.

## [0.4.6] - 2026-12-25

- **Third-person stereo**: the game's camera position is now restored right after each eye is rendered, so the chase camera never sees an eye-offset position. Added [stereo3p] log lines for diagnosis.
- **Startup**: Present is now hooked from the game's own swapchain, without creating a temporary D3D11 device (which loaded the NVIDIA shader compiler during the anti-cheat startup check). If that fails, the old method is used after 30 seconds. The log says which path was used.
- **Anti-aliasing**: AA is reapplied directly instead of being switched off and back on. Set GameAaBounce=1 to use the old method.
- **Settings**: switching ARMS changes Lean-to-Turn and Handlebar steering only if you have not set them yourself. Launcher presets change only the settings they list, and the VR menu quality presets no longer change AA. The launcher's Config.json fix matches GameAntiAliasing instead of forcing FXAA.
- **Descriptions**: every TT3VR.ini key now has a description.
- **Launcher**: new Performance 0.95 button sets only RenderScale=0.95. Sharpen fallback is 0.25. Uninstall offers to restore Config.json, which is backed up only once.
- **Removed** the unused foveated settings and RenderMode.
- **Right hand**: about 1 degree of hysteresis around the twist deadzone, and the twist roll fades in from zero.
- **Menus**: after dual stereo has run once, returning from the flat menu screen goes back to dual stereo after 3 scene frames instead of 60.
- Defaults are unchanged: RenderScale 1.00, Sharpen 0.25, 72 Hz, AutoQuality 0, arms on bars by default. Recommended Virtual Desktop codec: **H.264+**.

## [0.4.5] - 2026-12-24

### Fixed
- **Right-hand jitter in In-game Tracked mode with Twist Throttle**: while the right-hand twist was inside the 4 degree deadzone, the smoothed visible roll faded out slowly and the hand could jump between the twisted pose and the game's normal pose. Inside the deadzone the right hand now stays exactly on the game's pose, the same as the left hand. If you still see right-hand jitter, please report it with your TT3VR.log.

### Changed
- **Defaults match the tested settings**: default controller haptics intensity is now 0.60 (was 0.50) and default HUD size is now 0.80 (was 0.75). The launcher's Balanced preset now uses Sharpen 0.25, matching the default. Arms stay on the bars by default (ArmMode=ingame), and Twist Throttle stays off by default.

## [0.4.4] - 2026-12-24

> **Note:** In-game Tracked Arms is still being refined. Please comment with bugs (attach your TT3VR.log, next to TT3.exe) and have fun!

### Fixed
- **Third-person stereo**: in dual stereo, the left-eye pass (pass 0) is now re-applied to the view exactly like the right-eye pass, and the camera node transform is kept in sync for both eyes. Third-person / chase views no longer show a doubled or mismatched image, and chase-camera stereo depth is slightly gentler for easier fusion.
- **Twist throttle**: the right-hand twist is measured in controller space around the grip axis, so steering and lean no longer leak into it. The visible wrist roll shares the 4 degree deadzone and uses a smooth 45 ms filter, rolls around a stable grip-centred pivot, and the game's own finger IK is left untouched while gripping, so the right fingers stay wrapped around the grip like the left.

### Changed
- **Foliage-safe sharpening**: the sharpening pass now detects 1-pixel shimmer (foliage, fences, compression grain) and skips or gently tames it while keeping road and kerb edges crisp. Default Sharpen is now 0.25 (was 0.45), and the 72 Hz quality preset uses 0.25 too.
- **Stronger optional edge smoothing**: the optional extra edge-smoothing pass in the VR blit (Extra Edge Smooth, FXAA=1, off by default) now uses 6 search steps instead of 4 and a slightly stronger sub-pixel blend, for cleaner jagged foliage and road edges.

### Known issues
- In In-game Tracked arms mode with Twist Throttle on, the right hand can still jitter. Both options are off by default (ArmMode=ingame, HandlebarTwistThrottle=0).

## [0.4.3] - 2026-12-24

> **Note:** In-game Tracked Arms is still being refined. Please comment with bugs (attach your `TT3VR.log`, next to `TT3.exe`) and have fun!

### Fixed
- **Straight wrists in In-game Tracked mode**: the neutral rest pose now uses a straight hand that sits in line with your controller and forearm, instead of the game's bent handlebar grip pose (~40 deg of clip-on wrist bend). Grabbing the bars no longer overwrites your straight calibration rest pose. 1:1 pitch/yaw/roll tracking is unchanged.
- **Finger alignment**: off the bars, every finger now starts from the game's own hand pose and opens along the hand's natural forward and up directions, with one relaxed, slightly curved rest pose shared by all four fingers. Index, middle, ring and pinky stay in line with no odd splay; gripping closes them together.
- **Twist throttle stays on the grip**: the visible right-hand twist now rolls around the throttle grip's centreline (along the handlebar's long axis) instead of pivoting at the wrist, so the palm and curled fingers stay wrapped around the bar the way the normal game shows them.

## [0.4.2] - 2026-12-24

> **Note:** In-game Tracked Arms is still being refined — please comment or open an issue with your `TT3VR.log` if you spot any bugs!

### Added
- **Real in-game rider arms with In-game Tracked mode (`ArmMode=ingame_tracked`)**: tracks the game's actual gloved rider arms to your Quest 3 Touch controllers via the native PlayAll IK hook, with an automatic arm-length calibration prompt on first enable (default remains `ArmMode=ingame` on bars).
- **Grab-to-bars, finger & thumb tracking**: hands open naturally off the bars, close smoothly with analog grip/trigger (including 3-state index pointing and thumb lift), and snap cleanly onto the real handlebars when gripping within reach.
- **Direct 1:1 handlebar steering + lean**: turning the bars with your arms steers the front wheel directly alongside lean-to-turn when tracked arms are enabled (both auto-linked to Tracked mode).
- **Optional Twist Throttle checkbox**: sits right under Arms in the VR menu (OFF by default, never auto-enabled); rolls the right hand visibly on the grip when enabled.
- **Third-person stereo diagnostics**: logs per-eye view vectors and projection matrices at 1 Hz in chase cams for troubleshooting.

### Fixed
- **Tracked-arm wrist orientation**: replaced the guessed fixed controller angle with per-hand rest orientation captured on bar grab and at calibration, composed live with the game's handlebar pose for natural straight wrists and 1:1 3-DOF tracking.
- **Visible twist throttle roll**: applied directly in the `IKHandUpdateTarget` hook so right-hand throttle twist is visible without relying on `IKSimple2BonesSolver::Solve`.
- **Grip camera/brake conflict & full arm reach**: gripping the bars in tracked mode no longer switches cameras or locks rear brake (rear brake moves to `X` while gripping), and arm reach is decoupled from `WorldScale`.
- **Third-person chase cam stereo**: aligned chase-cam eye offset math with OpenXR eye vectors and comfortable convergence depth (helmet cam untouched).
- **Startup blur & config safety**: re-applies anti-aliasing cleanly on ride start, and arm calibration writes only its own INI keys so user settings like `RenderScale` are never overwritten.
- **Removed legacy VR boxes**: removed the old blocky generated arms option from the VR menu.

## [0.4.1] - 2026-12-24

### Fixed
- **Second-rider `arms_only` tracking & fallback label clarity**: pinned `RiderArmsHideState` to the owning rider pointer and debounced `g_in_helmet_view` so a second bike in the scene no longer spams `Hiding`/`Released` or clobbers helmet-view detection, added one-shot `[arms] Active state` diagnostics, and renamed the fallback arm option in the VR menu to `SIMPLE VR BOXES` so it is never mistaken for animated in-game motorcyclist arms.
- Fixed startup/post-reset blur by re-applying the game's full `GraphicOptions::Apply` pass (AntiAliasing, MotionBlur, SharpenRadiusFactor, SSAO/SSR, and PostProcessManager Dof/ColorGrading/Vignette) alongside the AA state bounce once riding begins.
- **In-game rider arms default & AI-rider visibility fix**: renamed `ArmMode` to `ingame` (default, real motorcyclist `arms_only` mesh on the handlebars) vs `generated` (optional Touch VR fallback; legacy `static`/`free` INI values remain accepted), disabled generated arms in `ingame` mode, marked inapplicable arm/grab/calibration settings as `N/A` in the VR menu, filtered `HelmetPlacementDetour`/`UpdateRiderArmsVisibility` to local Player 0 (`bike+0xA60 != 0 && bike+0x784 == 0`) so AI riders no longer clobber `g_in_helmet_view` or drop the `arms_only` restore state, and added an active visibility guard ensuring Player 0's `arms_only` view-0 flag (`0x0010`) stays set in first-person `ingame` mode.
- **Blurry image on first load-in until AA is toggled in Settings**: `GameAntiAliasing` now pushes the configured AA mode through the game's own `CVar<AntiAliasingMode>::UpdateValue` setter for both views (with AOB lookup + RVA fallback and a safe raw-write fallback) using a forced 0-to-desired transition once riding starts after post-switch reinit and after any later device reset, so the renderer rebuilds its AA pipeline automatically without fighting changes made in the game's Settings menu.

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
- **One-time headset controls tip** (`[VR] FirstRunTipShown=0`): floats a head-locked quick controls banner (`L3+R3`, `L3 tap`, `L3 hold`, `F10`) for 8 s or until any button press, persists `FirstRunTipShown=1`, and can be replayed via **Show controls tip** on the Advanced menu page.
- **Optional in-headset FPS / frametime counter** (`[VR] ShowFpsOverlay=0`): toggleable from the Advanced VR menu for a compact corner readout of FPS, CPU ms, and GPU ms.
- **Launcher `Config.json` pre-flight check**: inspects `%APPDATA%\TT Isle of Man Ride on the Edge 3\Config.json` for VR-unfriendly settings (`AntiAliasing`, `DynamicResolution`, `VSynch`, `WindowStyle`, `MotionBlur`, `DepthOfField`) with a one-click fix that backs up `Config.json.tt3vr-bak` first.
- **Patch-resilient offset verification (`src/vr/vr_aob.h`)**: verifies critical code and data RVAs at startup with byte-pattern checks, falls back to `.text` AOB scanning if a game patch shifts offsets, and cleanly disables only any unresolved feature instead of crashing.
- **Dead-code cleanup & release-script hardening**: removed unused NVAPI VRS foveation, Dash HUD capture, and AFR fallback paths (keeping legacy INI keys tolerated); `scripts/build-release.sh` now always rebuilds `TT3VR.asi` and `TT3VR-Launcher.exe` from source and verifies packaged SHA256 hashes.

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
