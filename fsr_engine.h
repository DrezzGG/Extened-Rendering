#pragma once
#include <GLES3/gl32.h>

bool FSR_Initialize();
void FSR_Shutdown();
bool FSR_Process(GLuint sourceTexture, int sourceWidth, int sourceHeight,
                 GLuint destinationFramebuffer, int outputWidth, int outputHeight);
const char* FSR_GetLastError();
