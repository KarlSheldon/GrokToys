#include "a500/video_out.hpp"
#include "video_d3d11.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <d3d11.h>
#include <d3dcompiler.h>

#include <wrl/client.h>

#include <cstring>
#include <vector>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "d3dcompiler.lib")
#pragma comment(lib, "dxgi.lib")

using Microsoft::WRL::ComPtr;

namespace a500 {
namespace {

const char* kShader = R"HLSL(
cbuffer Params : register(b0) {
  int mode; // 0 RGB, 1 composite, 2 RF
  int maskType;
  int frame;
  float chromaBw;
  float bleed;
  float sharpness;
  float signal;
  float noise;
  float ghost;
  float tuning;
  float scanline;
  float bloom;
  float persist;
  float curve;
  float maskStr;
  float conv;
  float reflection;
  float glare;
  float brightness;
  float contrast;
  float colour;
  float texW;
  float texH;
};
Texture2D srcTex : register(t0);
Texture2D prevTex : register(t1);
SamplerState samp : register(s0);

struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };

VSOut vs_main(uint id : SV_VertexID) {
  float2 p = float2((id << 1) & 2, id & 2);
  VSOut o;
  o.uv = p;
  o.pos = float4(p * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
  return o;
}

float hash(float2 p) {
  return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453);
}

float4 ps_main(VSOut pin) : SV_Target {
  float2 uv = pin.uv;
  float2 c = uv * 2.0 - 1.0;
  float r2 = dot(c, c);
  float2 cc = c * (1.0 + curve * 0.18 * r2);
  float2 suv = cc * 0.5 + 0.5;
  if (suv.x < 0 || suv.y < 0 || suv.x > 1 || suv.y > 1) return float4(0, 0, 0, 1);
  float hScale = (texW >= 1100.0) ? 2.0 : 1.0;
  float scanDiv = (texH >= 900.0) ? 2.0 : 1.0;
  float2 px = float2(1.0 / texW, 1.0 / texH);
  float3 rgb = srcTex.Sample(samp, suv).rgb;
  float3 rL = srcTex.Sample(samp, suv - float2(conv * px.x * 2.2 * hScale, 0)).rgb;
  float3 bR = srcTex.Sample(samp, suv + float2(conv * px.x * 2.2 * hScale, 0)).rgb;
  rgb = float3(rL.r, rgb.g, bR.b);
  if (mode > 0) {
    // MC1377 matrix, then a short horizontal chroma low-pass and a one-line PAL average.
    float3 c0 = rgb;
    float3 c1 = srcTex.Sample(samp, suv + float2(px.x * hScale * (2.0 + 4.0 * (1.0 - chromaBw)), 0)).rgb;
    float3 c2 = srcTex.Sample(samp, suv - float2(px.x * hScale * (2.0 + 4.0 * (1.0 - chromaBw)), 0)).rgb;
    float3 up = srcTex.Sample(samp, suv - float2(0, px.y * scanDiv)).rgb;
    float y0 = dot(c0, float3(0.30, 0.59, 0.11));
    float y1 = dot(c1, float3(0.30, 0.59, 0.11));
    float y2 = dot(c2, float3(0.30, 0.59, 0.11));
    float yu = dot(up, float3(0.30, 0.59, 0.11));
    float u = ((c0.b - y0) + (c1.b - y1) + (c2.b - y2)) * (0.492 / 3.0);
    float v = ((c0.r - y0) + (c1.r - y1) + (c2.r - y2)) * (0.877 / 3.0);
    float uu = ((up.b - yu) * 0.492);
    float vv = ((up.r - yu) * 0.877);
    float sign = fmod(floor((suv.y * texH) / scanDiv), 2.0) < 0.5 ? 1.0 : -1.0;
    u = 0.5 * (u + uu);
    v = 0.5 * (v * sign - vv * -sign) * sign;
    float x = (suv.x * texW) / hScale;
    float yy = (suv.y * texH) / scanDiv;
    float phase = 6.28318 * (0.625 * x + 0.75 * yy + 0.05 * frame);
    float y = dot(float3(y0, y1, y2), float3(0.5, 0.25, 0.25));
    y = lerp(y, y0, sharpness);
    y += bleed * 0.18 * (u * sin(phase) + v * cos(phase));
    if (mode == 2) {
      float snow = (hash(float2(x, yy + frame)) - 0.5) * noise * (1.15 - signal);
      float ghostY = srcTex.Sample(samp, suv - float2(px.x * hScale * (8.0 + tuning * 10.0), 0)).r;
      y = y * (0.35 + 0.65 * signal) + ghost * 0.55 * ghostY + snow;
      y += sin(6.28318 * (0.150 * x + 0.17 * frame)) * (0.04 * noise + 0.03 * tuning);
      u *= signal;
      v *= signal;
    }
    float R = y + v / 0.877;
    float B = y + u / 0.492;
    float G = (y - 0.30 * R - 0.11 * B) / 0.59;
    rgb = float3(R, G, B);
    rgb += max(y - 0.72, 0.0) * bloom * 1.4;
  }
  // Brightness, contrast and colour. Same place a TV puts them: after
  // demodulation, before the scanlines and the mask.
  {
    float yk = dot(rgb, float3(0.30, 0.59, 0.11));
    float uk = 0.492 * (rgb.b - yk);
    float vk = 0.877 * (rgb.r - yk);
    float cg = 0.25 + contrast * 1.5;
    yk = (yk - 0.5) * cg + 0.5 + (brightness - 0.5) * 0.55;
    uk *= colour * 2.0;
    vk *= colour * 2.0;
    float Rk = yk + vk / 0.877;
    float Bk = yk + uk / 0.492;
    float Gk = (yk - 0.30 * Rk - 0.11 * Bk) / 0.59;
    rgb = float3(Rk, Gk, Bk);
  }
  float row = floor((suv.y * texH) / scanDiv);
  if (fmod(row + frame, 2.0) > 0.5) rgb *= (1.0 - 0.72 * scanline);
  if (fmod(frame, 2.0) > 0.5) rgb *= (1.0 - 0.06 * scanline);
  float col = floor((suv.x * texW) / hScale);
  float keep = 1.0 - maskStr * 0.85;
  if (maskType == 2) {
    float m = fmod(col, 3.0);
    if (m > 0.5) rgb.r *= keep;
    if (abs(m - 1.0) > 0.5) rgb.g *= keep;
    if (m < 1.5) rgb.b *= keep;
  } else if (maskType == 1) {
    float m = fmod(floor(row / 2.0), 3.0);
    if (m > 0.5) rgb.r *= keep;
    if (abs(m - 1.0) > 0.5) rgb.g *= keep;
    if (m < 1.5) rgb.b *= keep;
  } else if (maskStr > 0.001) {
    float m = fmod(col + fmod(row, 2.0), 3.0);
    if (m > 0.5) rgb.r *= keep;
    if (abs(m - 1.0) > 0.5) rgb.g *= keep;
    if (m < 1.5) rgb.b *= keep;
  }
  rgb *= 1.0 - curve * 0.35 * r2;
  float3 prev = prevTex.Sample(samp, pin.uv).rgb;
  rgb = lerp(rgb, prev, persist);
  float2 g = float2(c.x, c.y + 0.35);
  float refl = exp(-(g.x * g.x * 1.6 + g.y * g.y * 3.5)) * reflection * 0.55;
  rgb += refl + glare * 0.12;
  return float4(saturate(rgb), 1);
}
)HLSL";

struct Params {
  int mode;
  int maskType;
  int frame;
  float chromaBw;
  float bleed;
  float sharpness;
  float signal;
  float noise;
  float ghost;
  float tuning;
  float scanline;
  float bloom;
  float persist;
  float curve;
  float maskStr;
  float conv;
  float reflection;
  float glare;
  float brightness;
  float contrast;
  float colour;
  float texW;
  float texH;
};

}  // namespace

struct VideoD3D11::Gpu {
  ComPtr<ID3D11Device> device;
  ComPtr<ID3D11DeviceContext> ctx;
  ComPtr<ID3D11Texture2D> src;
  ComPtr<ID3D11ShaderResourceView> srcSrv;
  ComPtr<ID3D11Texture2D> prev;
  ComPtr<ID3D11ShaderResourceView> prevSrv;
  ComPtr<ID3D11Texture2D> target;
  ComPtr<ID3D11RenderTargetView> rtv;
  ComPtr<ID3D11Texture2D> stage;
  ComPtr<ID3D11VertexShader> vs;
  ComPtr<ID3D11PixelShader> ps;
  ComPtr<ID3D11Buffer> cb;
  ComPtr<ID3D11SamplerState> samp;
  ComPtr<ID3D11RasterizerState> rs;
};

VideoD3D11::VideoD3D11() = default;
VideoD3D11::~VideoD3D11() { delete gpu_; }

bool VideoD3D11::init() {
  gpu_ = new Gpu();
  UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
  D3D_FEATURE_LEVEL level;
  HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, nullptr, 0,
                                 D3D11_SDK_VERSION, &gpu_->device, &level, &gpu_->ctx);
  if (FAILED(hr)) {
    hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, nullptr, 0, D3D11_SDK_VERSION,
                           &gpu_->device, &level, &gpu_->ctx);
  }
  if (FAILED(hr)) {
    delete gpu_;
    gpu_ = nullptr;
    return false;
  }
  ComPtr<ID3DBlob> vsb, psb, err;
  hr = D3DCompile(kShader, std::strlen(kShader), "video", nullptr, nullptr, "vs_main", "vs_4_0", 0, 0, &vsb,
                  &err);
  if (FAILED(hr)) {
    delete gpu_;
    gpu_ = nullptr;
    return false;
  }
  hr = D3DCompile(kShader, std::strlen(kShader), "video", nullptr, nullptr, "ps_main", "ps_4_0", 0, 0, &psb,
                  &err);
  if (FAILED(hr)) {
    delete gpu_;
    gpu_ = nullptr;
    return false;
  }
  gpu_->device->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &gpu_->vs);
  gpu_->device->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &gpu_->ps);
  D3D11_BUFFER_DESC bd{};
  bd.ByteWidth = (sizeof(Params) + 15u) & ~15u;
  bd.Usage = D3D11_USAGE_DYNAMIC;
  bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
  bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
  gpu_->device->CreateBuffer(&bd, nullptr, &gpu_->cb);
  D3D11_SAMPLER_DESC sd{};
  sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
  sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
  gpu_->device->CreateSamplerState(&sd, &gpu_->samp);
  D3D11_RASTERIZER_DESC rd{};
  rd.FillMode = D3D11_FILL_SOLID;
  rd.CullMode = D3D11_CULL_NONE;
  gpu_->device->CreateRasterizerState(&rd, &gpu_->rs);
  ready_ = true;
  return true;
}

static void make_tex(ID3D11Device* dev, int w, int h, UINT bind, UINT cpu, D3D11_USAGE usage,
                     ComPtr<ID3D11Texture2D>& tex) {
  D3D11_TEXTURE2D_DESC td{};
  td.Width = w;
  td.Height = h;
  td.MipLevels = 1;
  td.ArraySize = 1;
  td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  td.SampleDesc.Count = 1;
  td.Usage = usage;
  td.BindFlags = bind;
  td.CPUAccessFlags = cpu;
  dev->CreateTexture2D(&td, nullptr, &tex);
}

bool VideoD3D11::process(const uint32_t* src, uint32_t* dst, int w, int h, int frame, const VideoSettings& s) {
  if (!ready_ || !gpu_) return false;
  if (w != w_ || h != h_) {
    w_ = w;
    h_ = h;
    make_tex(gpu_->device.Get(), w, h, D3D11_BIND_SHADER_RESOURCE, D3D11_CPU_ACCESS_WRITE, D3D11_USAGE_DYNAMIC,
             gpu_->src);
    make_tex(gpu_->device.Get(), w, h, D3D11_BIND_SHADER_RESOURCE, 0, D3D11_USAGE_DEFAULT, gpu_->prev);
    make_tex(gpu_->device.Get(), w, h, D3D11_BIND_RENDER_TARGET, 0, D3D11_USAGE_DEFAULT, gpu_->target);
    make_tex(gpu_->device.Get(), w, h, 0, D3D11_CPU_ACCESS_READ, D3D11_USAGE_STAGING, gpu_->stage);
    gpu_->device->CreateShaderResourceView(gpu_->src.Get(), nullptr, &gpu_->srcSrv);
    gpu_->device->CreateShaderResourceView(gpu_->prev.Get(), nullptr, &gpu_->prevSrv);
    gpu_->device->CreateRenderTargetView(gpu_->target.Get(), nullptr, &gpu_->rtv);
    const float black[4] = {0.f, 0.f, 0.f, 1.f};
    gpu_->ctx->ClearRenderTargetView(gpu_->rtv.Get(), black);
    gpu_->ctx->CopyResource(gpu_->prev.Get(), gpu_->target.Get());
  }
  D3D11_MAPPED_SUBRESOURCE map{};
  if (FAILED(gpu_->ctx->Map(gpu_->src.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) return false;
  for (int y = 0; y < h; ++y) {
    auto* row = reinterpret_cast<uint8_t*>(map.pData) + y * map.RowPitch;
    for (int x = 0; x < w; ++x) {
      uint32_t p = src[y * w + x];
      row[x * 4 + 0] = static_cast<uint8_t>(p >> 16);
      row[x * 4 + 1] = static_cast<uint8_t>(p >> 8);
      row[x * 4 + 2] = static_cast<uint8_t>(p);
      row[x * 4 + 3] = 255;
    }
  }
  gpu_->ctx->Unmap(gpu_->src.Get(), 0);

  D3D11_MAPPED_SUBRESOURCE cb{};
  if (FAILED(gpu_->ctx->Map(gpu_->cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &cb))) return false;
  Params prm{};
  prm.mode = s.path == VideoPath::Rf ? 2 : s.path == VideoPath::Composite ? 1 : 0;
  prm.maskType = s.mask == CrtMask::Grille ? 2 : s.mask == CrtMask::Slot ? 1 : 0;
  prm.frame = frame;
  prm.chromaBw = s.chroma_bw;
  prm.bleed = s.bleed;
  prm.sharpness = s.sharpness;
  prm.signal = s.signal;
  prm.noise = s.noise;
  prm.ghost = s.ghost;
  prm.tuning = s.tuning;
  prm.scanline = s.scanline;
  prm.bloom = s.bloom;
  prm.persist = s.persistence;
  prm.curve = s.curvature;
  prm.maskStr = s.mask_strength;
  prm.conv = s.convergence;
  prm.reflection = s.reflection;
  prm.glare = s.glare;
  prm.brightness = s.brightness;
  prm.contrast = s.contrast;
  prm.colour = s.colour;
  prm.texW = static_cast<float>(w);
  prm.texH = static_cast<float>(h);
  std::memcpy(cb.pData, &prm, sizeof(prm));
  gpu_->ctx->Unmap(gpu_->cb.Get(), 0);

  D3D11_VIEWPORT vp{};
  vp.Width = static_cast<float>(w);
  vp.Height = static_cast<float>(h);
  vp.MaxDepth = 1;
  gpu_->ctx->RSSetViewports(1, &vp);
  gpu_->ctx->RSSetState(gpu_->rs.Get());
  gpu_->ctx->OMSetRenderTargets(1, gpu_->rtv.GetAddressOf(), nullptr);
  gpu_->ctx->VSSetShader(gpu_->vs.Get(), nullptr, 0);
  gpu_->ctx->PSSetShader(gpu_->ps.Get(), nullptr, 0);
  gpu_->ctx->PSSetConstantBuffers(0, 1, gpu_->cb.GetAddressOf());
  ID3D11ShaderResourceView* srvs[2] = {gpu_->srcSrv.Get(), gpu_->prevSrv.Get()};
  gpu_->ctx->PSSetShaderResources(0, 2, srvs);
  gpu_->ctx->PSSetSamplers(0, 1, gpu_->samp.GetAddressOf());
  gpu_->ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  gpu_->ctx->IASetInputLayout(nullptr);
  gpu_->ctx->Draw(3, 0);
  ID3D11ShaderResourceView* none[2] = {nullptr, nullptr};
  gpu_->ctx->PSSetShaderResources(0, 2, none);

  gpu_->ctx->CopyResource(gpu_->stage.Get(), gpu_->target.Get());
  gpu_->ctx->CopyResource(gpu_->prev.Get(), gpu_->target.Get());
  D3D11_MAPPED_SUBRESOURCE out{};
  if (FAILED(gpu_->ctx->Map(gpu_->stage.Get(), 0, D3D11_MAP_READ, 0, &out))) return false;
  for (int y = 0; y < h; ++y) {
    auto* row = reinterpret_cast<const uint8_t*>(out.pData) + y * out.RowPitch;
    for (int x = 0; x < w; ++x) {
      uint32_t r = row[x * 4 + 0];
      uint32_t g = row[x * 4 + 1];
      uint32_t b = row[x * 4 + 2];
      dst[y * w + x] = (r << 16) | (g << 8) | b;
    }
  }
  gpu_->ctx->Unmap(gpu_->stage.Get(), 0);
  return true;
}

}  // namespace a500
