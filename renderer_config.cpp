#include "renderer_config.h"
static RenderAPI g_api=RenderAPI::OPENGL_ES_2_0;
RenderAPI GetRenderAPI(){return g_api;}
bool SetRenderAPI(RenderAPI a){int v=(int)a;if(v<0||v>4)return false;g_api=a;return true;}
const char* GetRenderAPIName(RenderAPI a){switch(a){case RenderAPI::OPENGL_ES_2_0:return "OpenGL ES 2.0";case RenderAPI::OPENGL_ES_3_0:return "OpenGL ES 3.0";case RenderAPI::OPENGL_ES_3_1:return "OpenGL ES 3.1";case RenderAPI::OPENGL_ES_3_2:return "OpenGL ES 3.2";case RenderAPI::VULKAN_1_0:return "Vulkan 1.0 (backend unavailable)";default:return "Unknown";}}
int GetRenderAPIMajor(){return (g_api==RenderAPI::OPENGL_ES_3_0||g_api==RenderAPI::OPENGL_ES_3_1||g_api==RenderAPI::OPENGL_ES_3_2)?3:2;}
int GetRenderAPIMinor(){return g_api==RenderAPI::OPENGL_ES_3_1?1:(g_api==RenderAPI::OPENGL_ES_3_2?2:0);}
