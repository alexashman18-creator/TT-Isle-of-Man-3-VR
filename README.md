# TT3 VR — Native VR Mod for TT Isle of Man: Ride on the Edge 3

An open-source native DirectX 11 + OpenXR VR mod for **TT Isle of Man: Ride on the Edge 3** (Steam, KT Engine / PlayAll DX11), targeting Quest 3 via Virtual Desktop (VDXR) or SteamVR.

> **Status: Phase 2 — Playable OpenXR AFR Build (`TT3VR.asi`)**
> Drives full 6DOF headset rotation/position, per-eye asymmetric OpenXR FOV projection, helmet-shell anti-clipping, and DX11 SwapChain `Present` capture submitting stereo frames to OpenXR (compatible alongside ReShade's `dxgi.dll`).

## Credits
Engine offsets, PE fingerprinting, `Renderer::DoUpdate` / `ViewContext::InitFromCamera` hooks, and rider helmet-carry math are derived from [itsloopyo/tt-isle-of-man-ride-on-the-edge-3-headtracking](https://github.com/itsloopyo/tt-isle-of-man-ride-on-the-edge-3-headtracking) (MIT License).

## Installation (Quest 3 + Virtual Desktop / SteamVR)
Place the following beside `TT3.exe`:
- `version.dll` (Ultimate ASI Loader)
- `TT3VR.asi`
- `openxr_loader.dll` (Khronos OpenXR 1.0 loader)

### Recommended In-Game Settings
- **Window Mode:** Borderless Windowed
- **VSync:** Off (and FPS cap Uncapped / 200 FPS; the mod also forces `SyncInterval=0` while VR is active)
- **Resolution:** Start at `1920x1080` or `1920x1920` / `2048x2048` (custom square res if available) — `TT3VR.asi` blits the backbuffer to the OpenXR runtime's recommended per-eye swapchain resolution automatically.
- **Camera:** First-person / Helmet view.

## In-Game Controls
- **F10** (configurable in `TT3VR.ini`): Recenter VR view (zeros head position and yaw)
- **F11** (configurable in `TT3VR.ini`, `TrackingToggleKeyVK`): Toggle VR camera tracking ON/OFF
- **F9** (configurable in `TT3VR.ini`, `ProjectionToggleKeyVK`; was F12, which clashes with Steam screenshots): Toggle OpenXR asymmetric eye projection ON/OFF

Logs write to `TT3VR.log` and settings to `TT3VR.ini` beside `TT3.exe`.

## Building (Cross-compile on Linux with MinGW-w64)
```bash
cmake -S . -B _cmake_mingw -G Ninja -DCMAKE_TOOLCHAIN_FILE=toolchain-mingw64.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build _cmake_mingw
```
Builds both `TT3VR.asi` (Phase 2 main mod) and `TT3VRTest.asi` (Phase 1 feasibility test).

## Roadmap
- **Phase 1 (Done):** Per-eye camera-local offset & AFR feasibility verified (`TT3VRTest.asi`).
- **Phase 2 (Current):** Native OpenXR + DX11 AFR build (`TT3VR.asi`), 6DOF head tracking, asymmetric projection, helmet-shell carry.
- **Phase 3 (Planned):** Investigate PlayAll's native split-screen dual-view path (`ChangeSplitNextFrame`, `CreateSplitRenderTarget`, `CopySplitRT`) for same-frame stereo, floating `HudNode::DoRender` quad layer, and one-click GitHub Releases launcher.

## License
MIT License. See `LICENSE` and `THIRD-PARTY-NOTICES.md`.
