# AML FSR

An Android Mod Loader (AML) plugin for GTA San Andreas Android, focused on AMD FidelityFX Super Resolution 1 (FSR 1).

## Features
- FSR Setting tab in SAUtils
- FSR preset selection:
  - Ultra Quality (85%)
  - Quality (75%)
  - Balanced (67%)
  - Performance (50%)
- RCAS sharpness control with automatic config saving
- AMD FSR 1 EASU + RCAS compute-shader engine
- OpenGL ES 3.2 target only
- Configuration: `Configs/net.drezzamlfsr.ini`
- Diagnostic log: `AmlFsr.log` (directly in the existing GTA SA game-specific directory)
- AML's `GetAndroidDataPath()` supplies the existing `files/` directory; the plugin resolves its parent package directory without hardcoding `Android/data` or `Android_unprotected/data` paths. No separate AMLMods folder is created.

## Versioning
The initial release is `1.0.0`. Future versions follow semantic versioning:
- Major: `X.0.0` — major or breaking changes.
- Minor: `1.X.0` — new features or compatible additions.
- Patch: `1.0.X` — fixes and small corrections.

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
