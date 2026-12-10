# GLES 3.2 — Extened Rendering

Android Mod Loader plugin for GTA San Andreas Android. Current target: Android 2.00 first; ARM32 and ARM64 build outputs.

## Graphics API
The settings tab requests OpenGL ES 2.0, 3.0, 3.1, or 3.2 through EGL. The selected context is verified after eglMakeCurrent using GL_VERSION and GL_RENDERER. Unsupported requests fall back to the game's original context.

Important: requesting an ES 3.2 context does not replace GTA's RenderWare renderer or guarantee every game rendering operation uses ES 3.2. This branch currently contains an EGL context request/diagnostic layer, not a complete native renderer replacement. Vulkan remains unavailable.

## FSR settings
The menu exposes FSR enable, preset, and sharpness values and persists them in rendering.ini.
- Performance: 50% render-scale target
- Balanced: 59%
- Quality: 67%
- Ultra Quality: 77%
- Native: 100%, no upscaling

These are configuration targets only in this stage. FSR is NOT active in the game's frame pipeline yet. Real FSR requires render-target/resolution control, EASU upscaling, RCAS sharpening, and a verified final composite pass. The menu is not proof of live FSR.

## Config and logs
- rendering.ini stores API, FSR enable, preset, sharpness, and logging preference.
- Rendering.log records EGL attempts, fallback, active GL version, and renderer.
- API changes require a complete game restart.

## Outputs
- libGLES3.2_32.so — ARM32
- libGLES3.2_64.so — ARM64

Build success is not proof of runtime compatibility. Validate on GTA SA Android 2.00 before expanding support.
