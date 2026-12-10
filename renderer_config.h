#pragma once

// OpenGL ES 3.2 remains the required project target. Runtime verification is
// intentionally separate from EGL context creation to preserve game stability.
enum FSRPreset
{
    FSR_PRESET_ULTRA_QUALITY = 0,
    FSR_PRESET_QUALITY = 1,
    FSR_PRESET_BALANCED = 2,
    FSR_PRESET_PERFORMANCE = 3,
    FSR_PRESET_COUNT = 4
};

bool GetRendererFilePath(const char* relativePath, char* output, unsigned int outputSize);
void InitializeRendererConfig();
bool SaveRendererConfig();
void WriteRendererDiagnostic(const char* stage, const char* version,
    const char* renderer, const char* vendor, bool contextCreated, bool fallback);
bool IsFSREnabled();
bool SetFSREnabled(bool enabled);
int GetFSRMode();
bool SetFSRMode(int mode);
int GetFSRPreset();
const char* GetFSRPresetName(int preset);
float GetFSRScale();
bool SetFSRPreset(int preset);
int GetFSRSharpnessPercent();
bool SetFSRSharpnessPercent(int percent);
int GetFSRScalePercent();
bool SetFSRScalePercent(int percent);
float GetFSRSharpness();
