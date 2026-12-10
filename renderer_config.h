#pragma once
enum class RenderAPI { OPENGL_ES_2_0=0, OPENGL_ES_3_0=1, OPENGL_ES_3_1=2, OPENGL_ES_3_2=3, VULKAN_1_0=4 };
RenderAPI GetRenderAPI();
bool SetRenderAPI(RenderAPI api);
const char* GetRenderAPIName(RenderAPI api);
int GetRenderAPIMajor();
int GetRenderAPIMinor();
