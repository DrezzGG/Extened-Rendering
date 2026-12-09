#include <mod/amlmod.h>
#include <mod/logger.h>

// FastLoading32 - GTA SA Android v2.00 (ARM32)
// First build stage: verify AML loading and establish safe instrumentation.
// Do not alter game streaming internals until the target function and timing
// have been verified on the exact supported game build.

MYMOD(net.drezz.fastloading32, FastLoading32, 0.1.0, DrezzGG)

ON_MOD_LOAD()
{
    logger->SetTag("FastLoading32");
    logger->Info("FastLoading32 loaded; target ABI: armeabi-v7a");
}
