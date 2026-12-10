# AML FSR

An Android Mod Loader (AML) plugin for GTA San Andreas Android, focused on AMD FidelityFX Super Resolution 1 (FSR 1).

## Features
- Rendering Setting tab in SAUtils
- FSR preset selection:
  - Ultra Quality (77%)
  - Quality (67%)
  - Balanced (59%)
  - Performance (50%)
- AMD FSR 1 EASU + RCAS compute-shader engine
- OpenGL ES 3.2 target only
- Runtime diagnostics written to `Rendering.log`

## Important status
The EASU + RCAS compute engine is included in the source and build, but the GTA SA scene render-target integration is still under development. FSR does not yet process the game's final scene until that integration is completed and tested.

OpenGL ES 3.2 runtime detection and shader initialization must also be verified on-device.

## Platform
- GTA San Andreas Android
- Android Mod Loader (AML)
- ARM32 and ARM64 builds
- OpenGL ES 3.2

## Credits
- Drezz — project author
- Android Mod Loader (AML) — mod loading framework
- RusJJ — SAUtils / related tooling
- OpenAI ChatGPT — development assistance
- AMD — FidelityFX Super Resolution 1 algorithm

## Status
Development
