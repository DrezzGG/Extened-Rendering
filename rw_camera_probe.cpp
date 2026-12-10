#include <mod/amlmod.h>
#include <mod/logger.h>
#include <stdint.h>
#include <string.h>

// RenderWare camera/raster layout from the supplied AML Plugin-SDK.
// RwCamera.frameBuffer follows the 64-byte view matrix.
static size_t CameraFrameBufferOffset() {
    return sizeof(void*) == 8 ? 0x80u : 0x60u;
}
static size_t RasterWidthOffset() {
    return sizeof(void*) == 8 ? 0x18u : 0x0Cu;
}
static size_t RasterHeightOffset() {
    return sizeof(void*) == 8 ? 0x1Cu : 0x10u;
}
static size_t RasterDepthOffset() {
    return sizeof(void*) == 8 ? 0x20u : 0x14u;
}

template <typename T>
static T ReadField(const void* base, size_t offset) {
    T value{};
    if (base) memcpy(&value, static_cast<const uint8_t*>(base) + offset, sizeof(T));
    return value;
}

static void LogCameraTarget(const char* stage, void* camera) {
    if (!camera) return;

    void* raster = ReadField<void*>(camera, CameraFrameBufferOffset());
    if (!raster) {
        logger->Info("[GLES3.2][RWProbe] %s camera=%p framebuffer=null", stage, camera);
        return;
    }

    int width = ReadField<int>(raster, RasterWidthOffset());
    int height = ReadField<int>(raster, RasterHeightOffset());
    int depth = ReadField<int>(raster, RasterDepthOffset());

    // Avoid writing one log entry for every frame. Log only target changes.
    static void* lastCamera = nullptr;
    static void* lastRaster = nullptr;
    static int lastWidth = -1;
    static int lastHeight = -1;
    static int lastDepth = -1;
    if (camera != lastCamera || raster != lastRaster ||
        width != lastWidth || height != lastHeight || depth != lastDepth) {
        logger->Info("[GLES3.2][RWProbe] %s camera=%p raster=%p size=%dx%d depth=%d",
            stage, camera, raster, width, height, depth);
        lastCamera = camera;
        lastRaster = raster;
        lastWidth = width;
        lastHeight = height;
        lastDepth = depth;
    }
}

SDECL_HOOK(void*, RwCameraBeginUpdate, void* camera) {
    void* result = RwCameraBeginUpdate(camera);
    LogCameraTarget("BeginUpdate", camera);
    return result;
}

SDECL_HOOK(void*, RwCameraEndUpdate, void* camera) {
    LogCameraTarget("EndUpdate", camera);
    return RwCameraEndUpdate(camera);
}

void InstallRwCameraProbe() {
    void* game = aml->GetLibHandle("libGTASA.so");
    if (!game) {
        logger->Error("[GLES3.2][RWProbe] libGTASA.so not found");
        return;
    }

    HOOKSYM(RwCameraBeginUpdate, game, "_Z19RwCameraBeginUpdateP8RwCamera");
    HOOKSYM(RwCameraEndUpdate, game, "_Z17RwCameraEndUpdateP8RwCamera");
    logger->Info("[GLES3.2][RWProbe] RenderWare camera hooks installed");
}
