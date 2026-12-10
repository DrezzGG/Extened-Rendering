#include "renderer_config.h"

static FsrPreset g_fsrPreset=FsrPreset::QUALITY;
static bool g_fsrEnabled=false;
static int g_fsrSharpness=50;

// This plugin intentionally requests only OpenGL ES 3.2.
RenderAPI GetRenderAPI(){return RenderAPI::OPENGL_ES_3_2;}
bool SetRenderAPI(RenderAPI api){return api==RenderAPI::OPENGL_ES_3_2;}
const char* GetRenderAPIName(RenderAPI){return "OpenGL ES 3.2";}
int GetRenderAPIMajor(){return 3;}
int GetRenderAPIMinor(){return 2;}

bool GetFsrEnabled(){return g_fsrEnabled;}
void SetFsrEnabled(bool enabled){g_fsrEnabled=enabled;}
FsrPreset GetFsrPreset(){return g_fsrPreset;}
bool SetFsrPreset(FsrPreset preset){
    int value=static_cast<int>(preset);
    if(value<0||value>4)return false;
    g_fsrPreset=preset;
    return true;
}
const char* GetFsrPresetName(FsrPreset preset){
    switch(preset){
        case FsrPreset::PERFORMANCE:return "Performance";
        case FsrPreset::BALANCED:return "Balanced";
        case FsrPreset::QUALITY:return "Quality";
        case FsrPreset::ULTRA_QUALITY:return "Ultra Quality";
        case FsrPreset::NATIVE:return "Native";
        default:return "Unknown";
    }
}
int GetFsrRenderScalePercent(){
    switch(g_fsrPreset){
        case FsrPreset::PERFORMANCE:return 50;
        case FsrPreset::BALANCED:return 59;
        case FsrPreset::QUALITY:return 67;
        case FsrPreset::ULTRA_QUALITY:return 77;
        case FsrPreset::NATIVE:return 100;
        default:return 100;
    }
}
int GetFsrSharpness(){return g_fsrSharpness;}
bool SetFsrSharpness(int percent){
    if(percent<0||percent>100)return false;
    g_fsrSharpness=percent;
    return true;
}

static bool g_diagnosticLogEnabled=true;
bool GetDiagnosticLogEnabled(){return g_diagnosticLogEnabled;}
void SetDiagnosticLogEnabled(bool enabled){g_diagnosticLogEnabled=enabled;}
