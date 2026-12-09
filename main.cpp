
#include <mod/amlmod.h>
#include <mod/logger.h>

void InstallEGLCreateContextHook();

MYMOD(
    net.drezz.opengles32,
    Opengl_3.2,
    0.1.0,
    DrezzGG
)

ON_MOD_LOAD()
{
    logger->SetTag("Opengl_3.2");

    logger->Info(
        "[Opengl_3.2] Native OpenGL ES 3.2 module loaded"
    );

    logger->Info(
        "[Opengl_3.2] Installing EGL context hook"
    );

    InstallEGLCreateContextHook();
}
