#pragma once
#include <GLES3/gl32.h>
#include <EGL/egl.h>

bool FSR_Initialize();
void FSR_Shutdown();
void FSR_AbandonContext(EGLContext context);
bool FSR_Process(GLuint sourceTexture, int sourceWidth, int sourceHeight,
                 GLuint destinationFramebuffer, int outputWidth, int outputHeight);
const char* FSR_GetLastError();

// Runs a tiny synthetic texture through EASU and RCAS on the current GLES context.
bool FSR_RunSelfTest();
