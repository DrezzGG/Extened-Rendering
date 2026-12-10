# Better Rendering

Native Android Mod Loader plugin for GTA San Andreas Android 2.00 and 2.10.

Rendering API choices: OpenGL ES 2.0 (default), ES 3.0, ES 3.1, ES 3.2, and Vulkan 1.0. The plugin requests the selected EGL/OpenGL ES context and records the actual GL_VERSION after context activation. Unsupported requests fall back to the game's original context. Restart the game after changing the selection.

Vulkan 1.0 is shown as unavailable: this release does not contain a native Vulkan/RenderWare renderer backend, so selecting it does not activate Vulkan.

Outputs: libBetterRenderingApi32.so (ARM32) and libBetterRenderingApi64.so (ARM64).

Config: rendering.ini. Diagnostics: Rendering.log.

Author: DrezzGG
Status: Development; runtime compatibility must be tested on GTA SA Android 2.00 and 2.10.
