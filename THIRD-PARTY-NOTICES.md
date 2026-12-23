# Third-Party Notices

This project incorporates or builds upon the following open-source projects:

- **tt-isle-of-man-ride-on-the-edge-3-headtracking** by itsloopyo (MIT License)
  https://github.com/itsloopyo/tt-isle-of-man-ride-on-the-edge-3-headtracking
  Engine offsets, PE fingerprint matching, ViewContext/Renderer camera hook, and rider helmet-carry architecture.

- **Khronos OpenXR SDK Headers & Loader** (Apache-2.0 License)
  https://github.com/KhronosGroup/OpenXR-SDK
  OpenXR 1.0 headers in `extern/openxr/include/` and runtime loader `openxr_loader.dll`.

- **MinHook** by Tsuda Kageyu (BSD 2-Clause License)
  https://github.com/TsudaKageyu/minhook
  x64 function detouring library vendored in `extern/minhook`.

- **Ultimate ASI Loader** by ThirteenAG (MIT License)
  https://github.com/ThirteenAG/Ultimate-ASI-Loader
  Used as `version.dll` to load `.asi` plugins into `TT3.exe`.
Third-party licence texts for the bundled binaries are in the licenses/ folder of the release packages:
- licenses/Ultimate-ASI-Loader-LICENSE.txt (MIT)
- licenses/OpenXR-SDK-LICENSE-Apache-2.0.txt (Apache-2.0)
- licenses/MinHook-LICENSE.txt (BSD 2-Clause)
