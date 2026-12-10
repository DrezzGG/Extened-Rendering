#pragma once
enum class RenderAPI { OPENGL_ES_2_0=0, OPENGL_ES_3_0=1, OPENGL_ES_3_1=2, OPENGL_ES_3_2=3, VULKAN_1_0=4 };
enum class FsrPreset { PERFORMANCE=0, BALANCED=1, QUALITY=2, ULTRA_QUALITY=3, NATIVE=4 };
RenderAPI GetRenderAPI(); bool SetRenderAPI(RenderAPI api);
const char* GetRenderAPIName(RenderAPI api); int GetRenderAPIMajor(); int GetRenderAPIMinor();
bool GetFsrEnabled(); void SetFsrEnabled(bool enabled);
FsrPreset GetFsrPreset(); bool SetFsrPreset(FsrPreset preset);
const char* GetFsrPresetName(FsrPreset preset);
int GetFsrRenderScalePercent(); int GetFsrSharpness(); bool SetFsrSharpness(int percent);
