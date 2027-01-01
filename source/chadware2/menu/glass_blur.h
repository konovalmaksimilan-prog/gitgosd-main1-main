#pragma once

// Backdrop blur for the menu. The frame is copied off the swap chain, then
// run through the dual Kawase pyramid from https://github.com/itsRythem/ImGui-Blur:
// a 5-tap downsample on the way down and a 9-tap upsample on the way back.
// ImGui only ever sees the full-size result, so the plate is not a stretched thumbnail.

#include "../../../external/imgui/imgui.h"

#include <cstring>

#include <d3d11.h>
#include <d3dcompiler.h>

#pragma comment(lib, "d3dcompiler")

namespace GlassBlur
{
    struct Target
    {
        ID3D11Texture2D* tex = nullptr;
        ID3D11RenderTargetView* rtv = nullptr;
        ID3D11ShaderResourceView* srv = nullptr;
        UINT w = 0;
        UINT h = 0;

        void Release()
        {
            if (srv) { srv->Release(); srv = nullptr; }
            if (rtv) { rtv->Release(); rtv = nullptr; }
            if (tex) { tex->Release(); tex = nullptr; }
            w = h = 0;
        }
    };

    struct State
    {
        ID3D11Device* device = nullptr;
        ID3D11DeviceContext* context = nullptr;
        ID3D11VertexShader* vs = nullptr;
        ID3D11PixelShader* down = nullptr;
        ID3D11PixelShader* up = nullptr;
        ID3D11Buffer* cb = nullptr;
        ID3D11SamplerState* sampler = nullptr;
        ID3D11BlendState* blend = nullptr;
        ID3D11RasterizerState* raster = nullptr;
        ID3D11DepthStencilState* depth = nullptr;
        IDXGISwapChain* swap = nullptr;
        Target scene;
        Target level[5];
        Target result;
        UINT sceneW = 0;
        UINT sceneH = 0;
        DXGI_FORMAT sceneFormat = DXGI_FORMAT_UNKNOWN;
        bool shaders = false;
        bool ready = false;
    };

    inline State& Get()
    {
        static State state;
        return state;
    }

    inline void ReleaseTargets()
    {
        State& s = Get();
        s.scene.Release();
        for (Target& level : s.level)
            level.Release();
        s.result.Release();
        s.sceneW = s.sceneH = 0;
        s.sceneFormat = DXGI_FORMAT_UNKNOWN;
        s.ready = false;
    }

    inline void Shutdown()
    {
        State& s = Get();
        ReleaseTargets();
        if (s.depth) { s.depth->Release(); s.depth = nullptr; }
        if (s.raster) { s.raster->Release(); s.raster = nullptr; }
        if (s.blend) { s.blend->Release(); s.blend = nullptr; }
        if (s.sampler) { s.sampler->Release(); s.sampler = nullptr; }
        if (s.cb) { s.cb->Release(); s.cb = nullptr; }
        if (s.up) { s.up->Release(); s.up = nullptr; }
        if (s.down) { s.down->Release(); s.down = nullptr; }
        if (s.vs) { s.vs->Release(); s.vs = nullptr; }
        s.shaders = false;
        s.device = nullptr;
        s.context = nullptr;
    }

    inline void Init(ID3D11Device* device, ID3D11DeviceContext* context)
    {
        State& s = Get();
        if (s.device == device && s.context == context)
            return;
        Shutdown();
        s.device = device;
        s.context = context;
    }

    inline bool EnsureShaders()
    {
        State& s = Get();
        if (s.shaders)
            return s.vs && s.down && s.up;
        s.shaders = true;
        if (!s.device)
            return false;

        const char* vsSrc =
            "struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };\n"
            "VSOut main(uint id : SV_VertexID) {\n"
            "  float2 uv = float2((id << 1) & 2, id & 2);\n"
            "  VSOut o;\n"
            "  o.pos = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);\n"
            "  o.uv = uv;\n"
            "  return o;\n"
            "}\n";

        const char* downSrc =
            "cbuffer BlurConstants : register(b0) { float2 half_pixel; float offset; float noise; };\n"
            "Texture2D input_texture : register(t0);\n"
            "SamplerState input_sampler : register(s0);\n"
            "float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {\n"
            "  float4 sum = input_texture.Sample(input_sampler, uv) * 4.0;\n"
            "  sum += input_texture.Sample(input_sampler, uv - half_pixel * offset);\n"
            "  sum += input_texture.Sample(input_sampler, uv + half_pixel * offset);\n"
            "  sum += input_texture.Sample(input_sampler, uv + float2(half_pixel.x, -half_pixel.y) * offset);\n"
            "  sum += input_texture.Sample(input_sampler, uv - float2(half_pixel.x, -half_pixel.y) * offset);\n"
            "  return sum / 8.0;\n"
            "}\n";

        const char* upSrc =
            "cbuffer BlurConstants : register(b0) { float2 half_pixel; float offset; float noise; };\n"
            "Texture2D input_texture : register(t0);\n"
            "SamplerState input_sampler : register(s0);\n"
            "float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {\n"
            "  float4 sum = input_texture.Sample(input_sampler, uv + float2(-half_pixel.x * 2.0, 0.0) * offset);\n"
            "  sum += input_texture.Sample(input_sampler, uv + float2(-half_pixel.x, half_pixel.y) * offset) * 2.0;\n"
            "  sum += input_texture.Sample(input_sampler, uv + float2(0.0, half_pixel.y * 2.0) * offset);\n"
            "  sum += input_texture.Sample(input_sampler, uv + float2(half_pixel.x, half_pixel.y) * offset) * 2.0;\n"
            "  sum += input_texture.Sample(input_sampler, uv + float2(half_pixel.x * 2.0, 0.0) * offset);\n"
            "  sum += input_texture.Sample(input_sampler, uv + float2(half_pixel.x, -half_pixel.y) * offset) * 2.0;\n"
            "  sum += input_texture.Sample(input_sampler, uv + float2(0.0, -half_pixel.y * 2.0) * offset);\n"
            "  sum += input_texture.Sample(input_sampler, uv + float2(-half_pixel.x, -half_pixel.y) * offset) * 2.0;\n"
            "  return sum / 12.0;\n"
            "}\n";

        auto compile = [&](const char* src, const char* entry, const char* profile, ID3DBlob** blob) {
            return SUCCEEDED(D3DCompile(src, std::strlen(src), nullptr, nullptr, nullptr, entry, profile, 0, 0, blob, nullptr));
        };

        ID3DBlob* vsBlob = nullptr;
        ID3DBlob* downBlob = nullptr;
        ID3DBlob* upBlob = nullptr;
        if (!compile(vsSrc, "main", "vs_4_0", &vsBlob) || !compile(downSrc, "main", "ps_4_0", &downBlob) || !compile(upSrc, "main", "ps_4_0", &upBlob))
        {
            if (vsBlob) vsBlob->Release();
            if (downBlob) downBlob->Release();
            if (upBlob) upBlob->Release();
            return false;
        }

        const HRESULT vsHr = s.device->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &s.vs);
        const HRESULT downHr = s.device->CreatePixelShader(downBlob->GetBufferPointer(), downBlob->GetBufferSize(), nullptr, &s.down);
        const HRESULT upHr = s.device->CreatePixelShader(upBlob->GetBufferPointer(), upBlob->GetBufferSize(), nullptr, &s.up);
        vsBlob->Release();
        downBlob->Release();
        upBlob->Release();
        if (FAILED(vsHr) || FAILED(downHr) || FAILED(upHr))
            return false;

        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = 16;
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        if (FAILED(s.device->CreateBuffer(&bd, nullptr, &s.cb)))
            return false;

        D3D11_SAMPLER_DESC sd{};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        if (FAILED(s.device->CreateSamplerState(&sd, &s.sampler)))
            return false;

        D3D11_BLEND_DESC blendDesc{};
        blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        if (FAILED(s.device->CreateBlendState(&blendDesc, &s.blend)))
            return false;

        D3D11_RASTERIZER_DESC rasterDesc{};
        rasterDesc.FillMode = D3D11_FILL_SOLID;
        rasterDesc.CullMode = D3D11_CULL_NONE;
        rasterDesc.DepthClipEnable = TRUE;
        if (FAILED(s.device->CreateRasterizerState(&rasterDesc, &s.raster)))
            return false;

        D3D11_DEPTH_STENCIL_DESC depthDesc{};
        depthDesc.DepthEnable = FALSE;
        depthDesc.StencilEnable = FALSE;
        if (FAILED(s.device->CreateDepthStencilState(&depthDesc, &s.depth)))
            return false;

        return true;
    }

    inline bool CompatibleFormat(DXGI_FORMAT format)
    {
        switch (format)
        {
        case DXGI_FORMAT_R8G8B8A8_UNORM:
        case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        case DXGI_FORMAT_B8G8R8A8_UNORM:
        case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
        case DXGI_FORMAT_R8G8B8A8_TYPELESS:
        case DXGI_FORMAT_B8G8R8A8_TYPELESS:
            return true;
        default:
            return false;
        }
    }

    inline DXGI_FORMAT ViewFormat(DXGI_FORMAT format)
    {
        if (format == DXGI_FORMAT_R8G8B8A8_TYPELESS)
            return DXGI_FORMAT_R8G8B8A8_UNORM;
        if (format == DXGI_FORMAT_B8G8R8A8_TYPELESS)
            return DXGI_FORMAT_B8G8R8A8_UNORM;
        return format;
    }

    inline bool MakeSrv(ID3D11Texture2D* tex, DXGI_FORMAT format, ID3D11ShaderResourceView** out)
    {
        D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
        vd.Format = format;
        vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        vd.Texture2D.MipLevels = 1;
        return SUCCEEDED(Get().device->CreateShaderResourceView(tex, &vd, out));
    }

    inline bool MakeColorTarget(Target& target, UINT width, UINT height)
    {
        target.Release();
        D3D11_TEXTURE2D_DESC td{};
        td.Width = width;
        td.Height = height;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(Get().device->CreateTexture2D(&td, nullptr, &target.tex)))
            return false;
        if (FAILED(Get().device->CreateRenderTargetView(target.tex, nullptr, &target.rtv)))
            return false;
        if (!MakeSrv(target.tex, DXGI_FORMAT_R8G8B8A8_UNORM, &target.srv))
            return false;
        target.w = width;
        target.h = height;
        return true;
    }

    inline bool EnsureTargets(UINT width, UINT height, DXGI_FORMAT sourceFormat)
    {
        State& s = Get();
        if (s.scene.tex && s.result.srv && s.sceneW == width && s.sceneH == height && s.sceneFormat == sourceFormat)
            return s.level[0].rtv && s.result.rtv;

        ReleaseTargets();

        D3D11_TEXTURE2D_DESC td{};
        td.Width = width;
        td.Height = height;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = sourceFormat;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(s.device->CreateTexture2D(&td, nullptr, &s.scene.tex)) || !MakeSrv(s.scene.tex, ViewFormat(sourceFormat), &s.scene.srv))
        {
            ReleaseTargets();
            return false;
        }
        s.scene.w = width;
        s.scene.h = height;

        constexpr int kIterations = 3;
        for (int i = 0; i <= kIterations; ++i)
        {
            const UINT lw = std::max(1u, width >> i);
            const UINT lh = std::max(1u, height >> i);
            if (!MakeColorTarget(s.level[i], lw, lh))
            {
                ReleaseTargets();
                return false;
            }
        }
        if (!MakeColorTarget(s.result, width, height))
        {
            ReleaseTargets();
            return false;
        }

        s.sceneW = width;
        s.sceneH = height;
        s.sceneFormat = sourceFormat;
        return true;
    }

    inline void BindSwapChain(IDXGISwapChain* swap)
    {
        Get().swap = swap;
    }

    inline void Capture()
    {
        State& s = Get();
        s.ready = false;
        if (!s.device || !s.context || !EnsureShaders())
            return;

        ID3D11RenderTargetView* oldRtv = nullptr;
        ID3D11DepthStencilView* oldDsv = nullptr;
        s.context->OMGetRenderTargets(1, &oldRtv, &oldDsv);

        ID3D11Texture2D* back = nullptr;
        if (s.swap)
            s.swap->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&back));
        if (!back && oldRtv)
        {
            ID3D11Resource* resource = nullptr;
            oldRtv->GetResource(&resource);
            if (resource)
            {
                resource->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&back));
                resource->Release();
            }
        }
        if (!back)
        {
            if (oldRtv) oldRtv->Release();
            if (oldDsv) oldDsv->Release();
            return;
        }

        D3D11_TEXTURE2D_DESC backDesc{};
        back->GetDesc(&backDesc);
        if (backDesc.Width < 2 || backDesc.Height < 2 || !CompatibleFormat(backDesc.Format))
        {
            back->Release();
            if (oldRtv) oldRtv->Release();
            if (oldDsv) oldDsv->Release();
            return;
        }

        D3D11_VIEWPORT oldViewports[16]{};
        UINT viewportCount = 16;
        s.context->RSGetViewports(&viewportCount, oldViewports);
        ID3D11VertexShader* oldVs = nullptr;
        ID3D11PixelShader* oldPs = nullptr;
        ID3D11ShaderResourceView* oldSrv = nullptr;
        ID3D11SamplerState* oldSampler = nullptr;
        ID3D11Buffer* oldCb = nullptr;
        ID3D11BlendState* oldBlend = nullptr;
        ID3D11RasterizerState* oldRaster = nullptr;
        ID3D11DepthStencilState* oldDepth = nullptr;
        ID3D11InputLayout* oldLayout = nullptr;
        FLOAT blendFactor[4] = {};
        UINT sampleMask = 0xffffffffu;
        UINT stencilRef = 0;
        D3D11_PRIMITIVE_TOPOLOGY oldTopology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
        s.context->VSGetShader(&oldVs, nullptr, nullptr);
        s.context->PSGetShader(&oldPs, nullptr, nullptr);
        s.context->PSGetShaderResources(0, 1, &oldSrv);
        s.context->PSGetSamplers(0, 1, &oldSampler);
        s.context->PSGetConstantBuffers(0, 1, &oldCb);
        s.context->OMGetBlendState(&oldBlend, blendFactor, &sampleMask);
        s.context->RSGetState(&oldRaster);
        s.context->OMGetDepthStencilState(&oldDepth, &stencilRef);
        s.context->IAGetPrimitiveTopology(&oldTopology);
        s.context->IAGetInputLayout(&oldLayout);

        s.context->OMSetRenderTargets(0, nullptr, nullptr);
        ID3D11ShaderResourceView* unbind = nullptr;
        s.context->PSSetShaderResources(0, 1, &unbind);

        bool copied = false;
        if (EnsureTargets(backDesc.Width, backDesc.Height, backDesc.Format))
        {
            if (backDesc.SampleDesc.Count > 1)
            {
                s.context->ResolveSubresource(s.scene.tex, 0, back, 0, ViewFormat(backDesc.Format));
                copied = true;
            }
            else if (backDesc.Format == s.sceneFormat)
            {
                s.context->CopyResource(s.scene.tex, back);
                copied = true;
            }
        }
        back->Release();

        if (copied)
        {
            constexpr int kIterations = 3;
            constexpr float kOffset = 2.0f;
            s.context->IASetInputLayout(nullptr);
            s.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            s.context->VSSetShader(s.vs, nullptr, 0);
            s.context->PSSetSamplers(0, 1, &s.sampler);
            s.context->OMSetBlendState(s.blend, nullptr, 0xffffffffu);
            s.context->RSSetState(s.raster);
            s.context->OMSetDepthStencilState(s.depth, 0);

            auto pass = [&](ID3D11PixelShader* ps, ID3D11ShaderResourceView* src, Target& dst) {
                D3D11_VIEWPORT vp{};
                vp.Width = static_cast<float>(dst.w);
                vp.Height = static_cast<float>(dst.h);
                vp.MaxDepth = 1.0f;
                s.context->RSSetViewports(1, &vp);
                s.context->OMSetRenderTargets(1, &dst.rtv, nullptr);
                const float constants[4] = {
                    0.5f / static_cast<float>(dst.w),
                    0.5f / static_cast<float>(dst.h),
                    kOffset,
                    0.0f
                };
                s.context->UpdateSubresource(s.cb, 0, nullptr, constants, 0, 0);
                s.context->PSSetConstantBuffers(0, 1, &s.cb);
                s.context->PSSetShader(ps, nullptr, 0);
                s.context->PSSetShaderResources(0, 1, &src);
                s.context->Draw(3, 0);
                ID3D11ShaderResourceView* clear = nullptr;
                s.context->PSSetShaderResources(0, 1, &clear);
            };

            pass(s.down, s.scene.srv, s.level[0]);
            for (int i = 0; i < kIterations; ++i)
                pass(s.down, s.level[i].srv, s.level[i + 1]);
            for (int i = kIterations; i > 0; --i)
                pass(s.up, s.level[i].srv, s.level[i - 1]);
            pass(s.up, s.level[0].srv, s.result);
            s.ready = s.result.srv != nullptr;
        }

        s.context->IASetInputLayout(oldLayout);
        s.context->IASetPrimitiveTopology(oldTopology);
        s.context->VSSetShader(oldVs, nullptr, 0);
        s.context->PSSetShader(oldPs, nullptr, 0);
        s.context->PSSetShaderResources(0, 1, &oldSrv);
        s.context->PSSetSamplers(0, 1, &oldSampler);
        s.context->PSSetConstantBuffers(0, 1, &oldCb);
        s.context->OMSetBlendState(oldBlend, blendFactor, sampleMask);
        s.context->RSSetState(oldRaster);
        s.context->OMSetDepthStencilState(oldDepth, stencilRef);
        if (viewportCount > 0)
            s.context->RSSetViewports(viewportCount, oldViewports);
        s.context->OMSetRenderTargets(1, &oldRtv, oldDsv);

        if (oldLayout) oldLayout->Release();
        if (oldVs) oldVs->Release();
        if (oldPs) oldPs->Release();
        if (oldSrv) oldSrv->Release();
        if (oldSampler) oldSampler->Release();
        if (oldCb) oldCb->Release();
        if (oldBlend) oldBlend->Release();
        if (oldRaster) oldRaster->Release();
        if (oldDepth) oldDepth->Release();
        if (oldRtv) oldRtv->Release();
        if (oldDsv) oldDsv->Release();
    }

    inline bool Ready()
    {
        return Get().ready && Get().result.srv != nullptr;
    }

    inline ImTextureID Texture()
    {
        return static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(Get().result.srv));
    }
}
