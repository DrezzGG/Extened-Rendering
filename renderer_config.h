#pragma once

enum class RenderAPI { OPENGL_ES_3_2=3 };
enum class FsrPreset { PERFORMANCE=0, BALANCED=1, QUALITY=2, ULTRA_QUALITY=3, NATIVE=4 };

RenderAPI GetRenderAPI();
bool SetRenderAPI(RenderAPI api);
const char* GetRenderAPIName(RenderAPI api);
int GetRenderAPIMajor();
int GetRenderAPIMinor();

bool GetFsrEnabled();
void SetFsrEnabled(bool enabled);
FsrPreset GetFsrPreset();
bool SetFsrPreset(FsrPreset preset);
const char* GetFsrPresetName(FsrPreset preset);
int GetFsrRenderScalePercent();
int GetFsrSharpness();
bool SetFsrSharpness(int percent);

bool GetDiagnosticLogEnabled();
void SetDiagnosticLogEnabled(bool enabled);
