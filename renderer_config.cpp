#include "renderer_config.h"
static RenderAPI g_api=RenderAPI::OPENGL_ES_2_0;
static bool g_fsrEnabled=false;
static FsrPreset g_fsrPreset=FsrPreset::QUALITY;
static int g_fsrSharpness=50;
RenderAPI GetRenderAPI(){return g_api;}
bool SetRenderAPI(RenderAPI a){int v=(int)a;if(v<0||v>4)return false;g_api=a;return true;}
const char* GetRenderAPIName(RenderAPI a){switch(a){case RenderAPI::OPENGL_ES_2_0:return "OpenGL ES 2.0";case RenderAPI::OPENGL_ES_3_0:return "OpenGL ES 3.0";case RenderAPI::OPENGL_ES_3_1:return "OpenGL ES 3.1";case RenderAPI::OPENGL_ES_3_2:return "OpenGL ES 3.2";case RenderAPI::VULKAN_1_0:return "Vulkan (backend unavailable)";default:return "Unknown";}}
int GetRenderAPIMajor(){return (g_api==RenderAPI::OPENGL_ES_3_0||g_api==RenderAPI::OPENGL_ES_3_1||g_api==RenderAPI::OPENGL_ES_3_2)?3:2;}
int GetRenderAPIMinor(){return g_api==RenderAPI::OPENGL_ES_3_1?1:(g_api==RenderAPI::OPENGL_ES_3_2?2:0);}
bool GetFsrEnabled(){return g_fsrEnabled;} void SetFsrEnabled(bool v){g_fsrEnabled=v;}
FsrPreset GetFsrPreset(){return g_fsrPreset;}
bool SetFsrPreset(FsrPreset p){int v=(int)p;if(v<0||v>4)return false;g_fsrPreset=p;return true;}
const char* GetFsrPresetName(FsrPreset p){switch(p){case FsrPreset::PERFORMANCE:return "Performance";case FsrPreset::BALANCED:return "Balanced";case FsrPreset::QUALITY:return "Quality";case FsrPreset::ULTRA_QUALITY:return "Ultra Quality";case FsrPreset::NATIVE:return "Native";default:return "Unknown";}}
int GetFsrRenderScalePercent(){switch(g_fsrPreset){case FsrPreset::PERFORMANCE:return 50;case FsrPreset::BALANCED:return 59;case FsrPreset::QUALITY:return 67;case FsrPreset::ULTRA_QUALITY:return 77;case FsrPreset::NATIVE:return 100;default:return 100;}}
int GetFsrSharpness(){return g_fsrSharpness;}
bool SetFsrSharpness(int p){if(p<0||p>100)return false;g_fsrSharpness=p;return true;}
