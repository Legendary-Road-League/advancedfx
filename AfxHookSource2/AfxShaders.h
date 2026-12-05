#pragma once

#include <d3dcompiler.h>

// Compile an embedded shader for tools that ship entirely inside the hook DLL.
ID3DBlob *CompileShader(const char *source, const char *profile, const char *name);

void * LoadShaderFileInMemory(const wchar_t * fileName, size_t & outSize);

void * LoadFromAcsShaderFileInMemory(const wchar_t * fileName, int combo, size_t & outSize);
