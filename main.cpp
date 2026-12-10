#include <mod/amlmod.h>
#include <mod/logger.h>
#include <isautils.h>
#include <cstring>

void InstallEGLCreateContextHook();

static ISAUtils* g_saUtils = nullptr;

MYMOD(
    net.drezz.opengles32,
    Opengl_3.2,
    0.1.0,
    DrezzGG
)

BEGIN_DEPLIST()
    ADD_DEPENDENCY_VER(net.rusjj.gtasa.utils, 1.6)
END_DEPLIST()

ON_NEW_INTERFACE()
{
    if (name && std::strcmp(name, "SAUtils") == 0)
    {
        g_saUtils = (ISAUtils*)ptr;
        logger->Info("[Opengl_3.2] SAUtils interface detected");
    }
}

ON_MOD_LOAD()
{
    logger->SetTag("Opengl_3.2");

    logger->Info(
        "[Opengl_3.2] Native OpenGL ES 3.2 module loaded"
    );

    if (!g_saUtils)
    {
        logger->Error(
            "[Opengl_3.2] SAUtils interface unavailable; graphics settings cannot be registered"
        );
    }

    logger->Info(
        "[Opengl_3.2] Installing EGL context hook"
    );

    InstallEGLCreateContextHook();
}
