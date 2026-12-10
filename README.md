# Better Rendering

Native Android Mod Loader plugin for GTA San Andreas Android 2.00 and 2.10 (ARM32 and ARM64).

## Rendering API

The settings tab is named **Rendering API** and currently offers:

- OpenGL ES 2.0 (default)
- OpenGL ES 3.0
- OpenGL ES 3.1
- OpenGL ES 3.2
- Vulkan 1.0 (listed but unavailable in this build)

The plugin requests the selected EGL/OpenGL ES context and records the actual `GL_VERSION` after context activation. Unsupported requests fall back to the game's original context. Runtime compatibility must be tested on-device.

## Restart

Changing the API saves the selection immediately. Use the **Restart Required** menu button as a reminder, then close GTA San Andreas completely and launch it again. SAUtils does not expose a supported API for relaunching the game, so the button does not forcibly terminate or relaunch the process.

## Configuration and diagnostics

- `rendering.ini`: persistent settings, stored in the AML mod data directory.
- Config writes use a temporary file followed by rename to reduce the chance of a partially written config.
- `Rendering.log`: EGL attempts, fallback state, active GL version, and renderer information.

## Native Vulkan status

Vulkan 1.0 is not active in this release. Vulkan is a separate graphics API, not an EGL context version. A real Vulkan implementation requires a native Vulkan renderer integrated with GTA SA's RenderWare rendering path; selecting Vulkan in this menu does not provide that backend. The current release retains the game's EGL renderer for this selection.

Outputs:
- `libBetterRenderingApi32.so` (ARM32)
- `libBetterRenderingApi64.so` (ARM64)

Author: DrezzGG

Status: Development. Successful compilation does not prove runtime compatibility or a full native renderer replacement.
