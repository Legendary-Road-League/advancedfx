#pragma once

#include "SmokeTimer.h"
#include <d3d11.h>

// Depth-test timer anchors in the world pass and composite their colored wedges before the HUD.
namespace SmokeTimerDraw {
    void BeginDevice(ID3D11Device *device, ID3D11DeviceContext *deferred,
                     ID3D11VertexShader *triangleShader, ID3D11RasterizerState *rasterizer);
    void EndDevice();
    bool TestVisibility(ID3D11DeviceContext *context, ID3D11DepthStencilView *depth,
                        const D3D11_VIEWPORT &view, const std::vector<SmokeTimer::Marker> &markers);
    void Draw(ID3D11DeviceContext *context, ID3D11RenderTargetView *target,
              const std::vector<SmokeTimer::Marker> &markers, bool depthTested);
}
