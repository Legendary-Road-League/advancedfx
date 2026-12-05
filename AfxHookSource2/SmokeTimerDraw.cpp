#include "SmokeTimerDraw.h"
#include "AfxShaders.h"

#include <algorithm>
#include <cmath>
#include <wrl/client.h>

namespace SmokeTimerDraw {
namespace {
    // Borrow the fullscreen-triangle pipeline for the lifetime of the render target.
    ID3D11Device *device = nullptr;
    ID3D11DeviceContext *deferred = nullptr;
    ID3D11VertexShader *triangleShader = nullptr;
    ID3D11RasterizerState *rasterizer = nullptr;

    struct TimerConstants {
        float color[4], circle[4], edge[4];
    };

    bool initialized = false;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> pixelShader;
    Microsoft::WRL::ComPtr<ID3D11BlendState> blendState;
    Microsoft::WRL::ComPtr<ID3D11Buffer> constantBuffer;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> depthState;
    std::vector<Microsoft::WRL::ComPtr<ID3D11Predicate>> predicates;

    // Intersect the circle with two radial half-planes. Distances are in pixels for antialiased edges.
    void Init() {
        initialized = true;
        static const char shader[] = R"(
            cbuffer Timer : register(b0) { float4 color, circle, edge; }
            float4 main(float4 pos : SV_Position) : SV_Target {
                float2 p = float2(pos.x - circle.x, circle.y - pos.y);
                float arc = saturate(circle.z - length(p) + 0.5);
                float end = edge.x * p.y - edge.y * p.x;
                float sector = circle.w <= 0.5 ? min(p.x, end) : max(p.x, end);
                float coverage = circle.w >= 1 ? arc : arc * saturate(sector + 0.5);
                return float4(color.rgb, color.a * coverage);
            }
        )";
        Microsoft::WRL::ComPtr<ID3DBlob> code;
        code.Attach(CompileShader(shader, "ps_5_0", "mirv_smoketimer"));
        if (!code || FAILED(device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(),
                                                      nullptr, &pixelShader))) return;
        D3D11_BLEND_DESC blend{};
        auto &rt = blend.RenderTarget[0];
        rt.BlendEnable = TRUE;
        rt.SrcBlend = D3D11_BLEND_SRC_ALPHA;
        rt.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        rt.SrcBlendAlpha = D3D11_BLEND_ONE;
        rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        rt.BlendOp = rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        device->CreateBlendState(&blend, &blendState);
        D3D11_BUFFER_DESC buffer{};
        buffer.ByteWidth = sizeof(TimerConstants);
        buffer.Usage = D3D11_USAGE_DYNAMIC;
        buffer.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        buffer.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        device->CreateBuffer(&buffer, nullptr, &constantBuffer);
        D3D11_DEPTH_STENCIL_DESC depth{};
        depth.DepthEnable = TRUE;
        depth.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        depth.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
        device->CreateDepthStencilState(&depth, &depthState);
    }
}

void BeginDevice(ID3D11Device *newDevice, ID3D11DeviceContext *newContext,
                 ID3D11VertexShader *newShader, ID3D11RasterizerState *newRasterizer) {
    device = newDevice;
    deferred = newContext;
    triangleShader = newShader;
    rasterizer = newRasterizer;
}

void EndDevice() {
    pixelShader.Reset();
    blendState.Reset();
    constantBuffer.Reset();
    depthState.Reset();
    predicates.clear();
    initialized = false;
    device = nullptr;
    deferred = nullptr;
    triangleShader = nullptr;
    rasterizer = nullptr;
}

// Test the smoke center against the opaque scene before its depth buffer is detached.
// The HUD draw consumes the result on the GPU, so no depth readback stalls the game.
bool TestVisibility(ID3D11DeviceContext *context, ID3D11DepthStencilView *depth,
                    const D3D11_VIEWPORT &view, const std::vector<SmokeTimer::Marker> &markers) {
    if (markers.empty() || !deferred || !triangleShader || !device || !depth) return false;
    if (!initialized) Init();
    if (!depthState || !constantBuffer || view.Width <= 0 || view.Height <= 0) return false;
    while (predicates.size() < markers.size()) {
        Microsoft::WRL::ComPtr<ID3D11Predicate> predicate;
        D3D11_QUERY_DESC query{D3D11_QUERY_OCCLUSION_PREDICATE, D3D11_QUERY_MISC_PREDICATEHINT};
        if (FAILED(device->CreatePredicate(&query, &predicate))) return false;
        predicates.push_back(std::move(predicate));
    }
    deferred->OMSetRenderTargets(0, nullptr, depth);
    deferred->OMSetDepthStencilState(depthState.Get(), 0);
    deferred->RSSetState(rasterizer);
    deferred->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    deferred->VSSetShader(triangleShader, nullptr, 0);
    deferred->VSSetConstantBuffers(0, 1, constantBuffer.GetAddressOf());
    for (size_t i = 0; i < markers.size(); ++i) {
        const auto &marker = markers[i];
        const float x = std::floor(view.TopLeftX + (1 + marker.x) * view.Width * 0.5f);
        const float y = std::floor(view.TopLeftY + (1 - marker.y) * view.Height * 0.5f);
        const float z = view.MinDepth + marker.depth * (view.MaxDepth - view.MinDepth);
        D3D11_VIEWPORT sample{x, y, 1, 1, z, z};
        deferred->RSSetViewports(1, &sample);
        deferred->Begin(predicates[i].Get());
        deferred->Draw(3, 0);
        deferred->End(predicates[i].Get());
    }
    Microsoft::WRL::ComPtr<ID3D11CommandList> list;
    if (FAILED(deferred->FinishCommandList(FALSE, &list))) return false;
    context->ExecuteCommandList(list.Get(), TRUE);
    return true;
}

// Draw into the scene image immediately before the spectator HUD, using one small viewport per pie.
void Draw(ID3D11DeviceContext *context, ID3D11RenderTargetView *target,
          const std::vector<SmokeTimer::Marker> &markers, bool depthTested) {
    if (!deferred || !triangleShader || !rasterizer || !device) return;
    if (!initialized) Init();
    if (!pixelShader || !blendState || !constantBuffer) return;
    D3D11_VIEWPORT view{};
    UINT count = 1;
    context->RSGetViewports(&count, &view);
    if (!count || view.Width <= 0 || view.Height <= 0) return;

    D3D11_RENDER_TARGET_VIEW_DESC desc;
    target->GetDesc(&desc);
    const bool srgb = desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB
                   || desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB
                   || desc.Format == DXGI_FORMAT_B8G8R8X8_UNORM_SRGB;
    const auto channel = [srgb](unsigned char c) {
        const float v = c / 255.0f;
        if (!srgb) return v;
        return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
    };
    deferred->OMSetRenderTargets(1, &target, nullptr);
    deferred->OMSetBlendState(blendState.Get(), nullptr, 0xffffffff);
    deferred->RSSetState(rasterizer);
    deferred->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    deferred->VSSetShader(triangleShader, nullptr, 0);
    deferred->VSSetConstantBuffers(0, 1, constantBuffer.GetAddressOf());
    deferred->PSSetShader(pixelShader.Get(), nullptr, 0);
    deferred->PSSetConstantBuffers(0, 1, constantBuffer.GetAddressOf());

    const float radius = view.Height / 48.0f;
    for (size_t i = 0; i < markers.size(); ++i) {
        const auto &marker = markers[i];
        const float x = view.TopLeftX + (1.0f + marker.x) * 0.5f * view.Width;
        const float y = view.TopLeftY + (1.0f - marker.y) * 0.5f * view.Height;
        const float angle = marker.remaining * 6.2831853f;
        const TimerConstants constants = {
            {channel(marker.r), channel(marker.g), channel(marker.b), marker.a / 255.0f},
            {x, y, radius, marker.remaining}, {std::sin(angle), std::cos(angle)}
        };
        D3D11_MAPPED_SUBRESOURCE mapped;
        if (FAILED(deferred->Map(constantBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) break;
        memcpy(mapped.pData, &constants, sizeof(constants));
        deferred->Unmap(constantBuffer.Get(), 0);
        const float left = (std::max)(view.TopLeftX, x - radius - 1);
        const float top = (std::max)(view.TopLeftY, y - radius - 1);
        const float right = (std::min)(view.TopLeftX + view.Width, x + radius + 1);
        const float bottom = (std::min)(view.TopLeftY + view.Height, y + radius + 1);
        D3D11_VIEWPORT pie{left, top, right - left, bottom - top, 0, 1};
        deferred->RSSetViewports(1, &pie);
        if (depthTested && i < predicates.size())
            deferred->SetPredication(predicates[i].Get(), FALSE);
        deferred->Draw(3, 0);
    }
    Microsoft::WRL::ComPtr<ID3D11CommandList> list;
    if (SUCCEEDED(deferred->FinishCommandList(FALSE, &list)))
        context->ExecuteCommandList(list.Get(), TRUE);
}
}
