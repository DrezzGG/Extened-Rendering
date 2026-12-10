# Extened Rendering — OpenGL ES 3.2

Android Mod Loader plugin for GTA San Andreas Android. Intended game targets: Android 2.00 and 2.10; ARM32 and ARM64 builds.

## Rendering Setting
The settings tab is named **Rendering Setting**. OpenGL ES 3.2 is the only requested API. The EGL hook requests an ES 3.2 context and records the active GL version and renderer. If the driver rejects ES 3.2, the original game context may be retained; check Rendering.log.

A successful ES 3.2 context request does not replace the RenderWare renderer or guarantee that the game renders all passes through a new ES 3.2 pipeline.

## FSR status
The menu and rendering.ini expose FSR enable, preset, and sharpness configuration. The current branch does not yet contain a verified GTA frame capture/render-target integration. Therefore these settings are configuration only and must not be described as active FSR upscaling yet.

A real FSR 1 path needs:
1. A supported lower-resolution scene render target.
2. EASU upscaling from that target to display resolution.
3. RCAS sharpening after EASU.
4. Final composition into the game's presentation framebuffer.
5. Runtime validation on both GTA SA Android 2.00 and 2.10.

AMD FSR 1 is a spatial upscaler made of EASU and RCAS; it requires an actual input image and output pass, not only a menu value. See [AMD GPUOpen FSR 1](https://gpuopen.com/fidelityfx-superresolution/).

## Config
The sample configuration is in config/rendering.ini. At runtime the plugin reads/writes rendering.ini under the AML data path.

## Build outputs
- libGLES3.2_32.so — ARM32
- libGLES3.2_64.so — ARM64

A successful build is not proof of runtime compatibility. Validate each GTA version independently.
