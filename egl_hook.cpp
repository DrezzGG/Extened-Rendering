#include <mod/amlmod.h>
#include <mod/logger.h>
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include "renderer_config.h"
#include "render_trace.h"
#include <cstdio>
#include <cstring>

// EGL hooks are intentionally not installed while isolating the startup crash.
// The game's own EGL context creation remains untouched.
void InstallEGLCreateContextHook()
{
    logger->Info("[GLES3.2] EGL hooks disabled for startup isolation; game context is untouched");
}
