#include "gsg/render/globe_gpu.hpp"

#include <d3dcompiler.h>

#include <cstring>
#include <string>

#pragma comment(lib, "d3dcompiler.lib")

namespace gsg::render {
namespace {

constexpr const char* k_hlsl = R"HLSL(
cbuffer GlobeCB : register(b0) {
  float4x4 viewProj;
  float3 eye;
  float radiusSq;
  float3 lightDir;
  float ambient;
  float3 albedo;
  float limbStrength;
  float4 lineColor;
  float3 center;
  float frontEps;
  float3 sunPos;
  float _padSun;
};

struct VSIn {
  float3 pos : POSITION;
  float3 nrm : NORMAL;
};

struct VSOut {
  float4 clip : SV_POSITION;
  float3 world : TEXCOORD0;
  float3 nrm : TEXCOORD1;
  float front : TEXCOORD2;
};

struct VSOutLine {
  float4 clip : SV_POSITION;
  float3 world : TEXCOORD0;
  float front : TEXCOORD1;       // planar metric at this sample (lerps along chord)
  float segFrontMax : TEXCOORD2; // max planar metric of the two segment ends
};

VSOut VSMain(VSIn i) {
  VSOut o;
  o.world = i.pos;
  o.nrm = normalize(i.nrm);
  o.clip = mul(viewProj, float4(i.pos, 1.0));
  float3 toEye = eye - center;
  o.front = dot(i.pos - center, toEye);
  return o;
}

// Border lines: POSITION = this endpoint, NORMAL = the other endpoint of the
// same segment (not a shading normal). Far-side chords that hug the silhouette
// stay on the Earth disk (stencil cannot reject them); we cull by source ends.
VSOutLine VSLine(VSIn i) {
  VSOutLine o;
  o.world = i.pos;
  o.clip = mul(viewProj, float4(i.pos, 1.0));
  float3 ec = eye - center;
  float frontThis = dot(i.pos - center, ec);
  float frontOther = dot(i.nrm - center, ec);
  o.front = frontThis;
  o.segFrontMax = max(frontThis, frontOther);
  return o;
}

float4 PSSphere(VSOut i) : SV_TARGET {
  float3 n = normalize(i.nrm);
  float3 l = normalize(lightDir);
  float3 v = normalize(eye - i.world);
  // Half-Lambert wrap: sunward side brighter with a soft day/night falloff.
  float day = saturate(dot(n, l) * 0.5 + 0.5);
  float intensity = ambient + (1.0 - ambient) * (day * day);
  float ndotv = saturate(dot(n, v));
  float limb = 1.0 - limbStrength * (1.0 - ndotv);
  intensity *= saturate(limb);
  return float4(albedo * intensity, 1.0);
}

float4 PSLine(VSOutLine i) : SV_TARGET {
  // Planar front half-space (same metric as CPU is_front_facing). Conical
  // silhouette alone is *looser* for interior chord samples than for on-sphere
  // points, so far-side chords that graze the limb still pass a cone test and
  // paint detached white dashes on the disk. Require a visible source end and
  // a front-facing sample along the chord.
  clip(i.segFrontMax - radiusSq + frontEps);
  clip(i.front - radiusSq + frontEps);

  float3 pc = i.world - center;
  float3 ec = eye - center;
  float lenP2 = dot(pc, pc);
  float lenE2 = dot(ec, ec);
  // Keep samples on the unit sphere — no outward float (void freckles) and no
  // deep bay shortcuts. Do not sink the uploaded radius below 1.0.
  clip(radiusSq * 1.0002 - lenP2);
  clip(lenP2 - radiusSq * 0.990);

  // Conical limb match; tiny inset only so real ADM0 coasts stay on the rim.
  float cosA = dot(pc, ec) * rsqrt(max(lenP2 * lenE2, 1e-20));
  float cosH = sqrt(radiusSq) * rsqrt(max(lenE2, 1e-20));
  clip(cosA - cosH - 1e-3);

  float3 dir = normalize(i.world - eye);
  float3 eyeToC = center - eye;
  float tca = dot(eyeToC, dir);
  float d2 = dot(eyeToC, eyeToC) - tca * tca;
  clip(radiusSq - d2);
  float thc = sqrt(max(radiusSq - d2, 0.0));
  float tFront = tca - thc;
  float tFrag = length(i.world - eye);
  clip(0.05 - (tFrag - tFront));
  return lineColor;
}

// Selection fill + outline ribbon. Not PSLine: that shader's
// `clip(radiusSq * 1.0002 - lenP2)` deleted the old 1.003/1.004 highlight
// shells, so a click updated the panel and left only the red marker.
// Constants match gsg::globe::k_highlight_min_r2 / k_highlight_max_r2.
float4 PSHighlight(VSOut i) : SV_TARGET {
  float3 pc = i.world - center;
  float3 ec = eye - center;
  float lenP2 = dot(pc, pc);
  clip(lenP2 - radiusSq * 1.0004);
  clip(radiusSq * 1.04 - lenP2);
  float lenP = sqrt(max(lenP2, 1e-20));
  // Front hemisphere of the unit globe (same horizon as is_front_facing).
  // Keeps a depth-biased back-face shell from tinting the near side.
  clip(dot(pc, ec) - lenP * sqrt(radiusSq));
  return lineColor;
}

struct VSInColor {
  float3 pos : POSITION;
  float3 nrm : NORMAL;
  float3 color : COLOR;
};

struct VSOutColor {
  float4 clip : SV_POSITION;
  float3 world : TEXCOORD0;
  float3 nrm : TEXCOORD1;
  float3 color : TEXCOORD2;
  float3 bodyCenter : TEXCOORD3;
};

struct PSOutDepth {
  float4 color : SV_TARGET;
  float depth : SV_DEPTH;
};

// Billboard: pos = center, nrm.xy = corner (±1), nrm.z = world radius.
VSOutColor VSSpaceBillboard(VSInColor i) {
  VSOutColor o;
  float3 body = i.pos;
  float2 corner = i.nrm.xy;
  float radius = max(i.nrm.z, 1e-4);
  float3 toEye = normalize(eye - body);
  float3 up = float3(0.0, 1.0, 0.0);
  float3 right = cross(up, toEye);
  float rlen = length(right);
  if (rlen < 1e-4) {
    right = float3(1.0, 0.0, 0.0);
  } else {
    right /= rlen;
  }
  up = cross(toEye, right);
  float3 world = body + (right * corner.x + up * corner.y) * radius;
  o.world = world;
  o.nrm = float3(corner, radius);
  o.color = i.color;
  o.bodyCenter = body;
  o.clip = mul(viewProj, float4(world, 1.0));
  return o;
}

VSOutColor VSColor(VSInColor i) {
  VSOutColor o;
  o.world = i.pos;
  o.nrm = normalize(i.nrm);
  o.color = i.color;
  o.bodyCenter = i.pos;
  o.clip = mul(viewProj, float4(i.pos, 1.0));
  return o;
}

PSOutDepth PSSpaceBody(VSOutColor i) {
  float2 c = i.nrm.xy;
  float rr = dot(c, c);
  clip(1.0 - rr);
  float z = sqrt(saturate(1.0 - rr));
  float radius = max(i.nrm.z, 1e-4);
  float3 toEye = normalize(eye - i.bodyCenter);
  float3 up = float3(0.0, 1.0, 0.0);
  float3 right = cross(up, toEye);
  float rlen = length(right);
  if (rlen < 1e-4) {
    right = float3(1.0, 0.0, 0.0);
  } else {
    right /= rlen;
  }
  up = cross(toEye, right);
  float3 n = normalize(right * c.x + up * (-c.y) + toEye * z);
  float3 surface = i.bodyCenter + n * radius;
  float3 l = normalize(sunPos - i.bodyCenter);
  // Half-Lambert wrap: round lit spheres, not flat/half disks.
  float day = saturate(dot(n, l) * 0.5 + 0.5);
  float intensity = 0.48 + 0.52 * (day * day);
  float ndotv = saturate(dot(n, toEye));
  intensity *= saturate(1.0 - 0.22 * (1.0 - ndotv));
  float4 clipPos = mul(viewProj, float4(surface, 1.0));
  PSOutDepth o;
  o.color = float4(i.color * intensity, 1.0);
  o.depth = clipPos.z / clipPos.w;
  return o;
}

float4 PSSpaceRing(VSOutColor i) : SV_TARGET {
  float3 n = normalize(i.nrm);
  float3 l = normalize(sunPos - i.world);
  float ndotl = saturate(abs(dot(n, l)));
  float intensity = 0.58 + 0.42 * ndotl;
  return float4(i.color * intensity, 1.0);
}

// Emissive sun core — never lit from sunPos (avoids dark shell). Writes
// sphere-impostor depth so the disk wins limb fights against the Earth mesh.
PSOutDepth PSSpaceEmissive(VSOutColor i) {
  float2 c = i.nrm.xy;
  float rr = dot(c, c);
  clip(1.0 - rr);
  float z = sqrt(saturate(1.0 - rr));
  float radius = max(i.nrm.z, 1e-4);
  float3 toEye = normalize(eye - i.bodyCenter);
  float3 surface = i.bodyCenter + toEye * (z * radius);
  float4 clipPos = mul(viewProj, float4(surface, 1.0));
  float soft = saturate(1.0 - rr);
  float core = soft * soft;
  // Hot bright core with warm falloff — reads as a star, not pale cream.
  float3 col = i.color * (0.95 + 0.60 * core);
  PSOutDepth o;
  o.color = float4(saturate(col), 1.0);
  o.depth = clipPos.z / clipPos.w;
  return o;
}

float4 PSSpaceGlow(VSOutColor i) : SV_TARGET {
  float2 c = i.nrm.xy;
  float rr = dot(c, c);
  clip(1.0 - rr);
  float d = sqrt(rr);
  float a = saturate(1.0 - d);
  a = a * a * 0.55;
  return float4(i.color * a, a);
}

float4 PSSpaceLine(VSOutColor i) : SV_TARGET {
  return float4(i.color, 1.0);
}

float4 PSSpacePoint(VSOutColor i) : SV_TARGET {
  return float4(i.color, 1.0);
}
)HLSL";

using Microsoft::WRL::ComPtr;

bool compile(const char* entry, const char* target, ID3DBlob** blob,
             std::string& err) {
  ComPtr<ID3DBlob> errors;
  const UINT flags =
#if defined(_DEBUG)
      D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION;
#else
      D3DCOMPILE_OPTIMIZATION_LEVEL3;
#endif
  const HRESULT hr =
      D3DCompile(k_hlsl, std::strlen(k_hlsl), "globe_gpu.hlsl", nullptr,
                 nullptr, entry, target, flags, 0, blob, &errors);
  if (FAILED(hr)) {
    if (errors) {
      err.assign(static_cast<const char*>(errors->GetBufferPointer()),
                 static_cast<std::size_t>(errors->GetBufferSize()));
    } else {
      err = "D3DCompile failed";
    }
    return false;
  }
  return true;
}

}  // namespace

GlobeGpu::~GlobeGpu() {
  if (cb_upload_ && cb_mapped_) {
    cb_upload_->Unmap(0, nullptr);
    cb_mapped_ = nullptr;
  }
}

bool GlobeGpu::try_init(ID3D12Device* device) {
  if (!device) {
    return false;
  }
  ready_ = false;
  if (!create_root_signature(device)) {
    return false;
  }
  if (!create_psos(device)) {
    return false;
  }

  D3D12_HEAP_PROPERTIES upload{};
  upload.Type = D3D12_HEAP_TYPE_UPLOAD;
  D3D12_RESOURCE_DESC cb_desc{};
  cb_desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  // Six 256-byte slots: ADM0, ADM1, country outline, region outline,
  // country fill, region fill.
  cb_desc.Width = 256u * 8u;
  cb_desc.Height = 1;
  cb_desc.DepthOrArraySize = 1;
  cb_desc.MipLevels = 1;
  cb_desc.SampleDesc.Count = 1;
  cb_desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  if (FAILED(device->CreateCommittedResource(
          &upload, D3D12_HEAP_FLAG_NONE, &cb_desc,
          D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
          IID_PPV_ARGS(&cb_upload_)))) {
    return false;
  }
  if (FAILED(cb_upload_->Map(0, nullptr, &cb_mapped_))) {
    return false;
  }

  D3D12_DESCRIPTOR_HEAP_DESC dsv{};
  dsv.NumDescriptors = 1;
  dsv.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
  dsv.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
  if (FAILED(device->CreateDescriptorHeap(&dsv, IID_PPV_ARGS(&dsv_heap_)))) {
    return false;
  }

  ready_ = true;
  return true;
}

bool GlobeGpu::create_root_signature(ID3D12Device* device) {
  D3D12_ROOT_PARAMETER param{};
  param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
  param.Descriptor.ShaderRegister = 0;
  param.Descriptor.RegisterSpace = 0;
  param.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

  D3D12_ROOT_SIGNATURE_DESC desc{};
  desc.NumParameters = 1;
  desc.pParameters = &param;
  desc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

  ComPtr<ID3DBlob> sig;
  ComPtr<ID3DBlob> err;
  if (FAILED(D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1,
                                         &sig, &err))) {
    return false;
  }
  return SUCCEEDED(device->CreateRootSignature(
      0, sig->GetBufferPointer(), sig->GetBufferSize(), IID_PPV_ARGS(&root_)));
}

bool GlobeGpu::create_psos(ID3D12Device* device) {
  std::string err;
  ComPtr<ID3DBlob> vs;
  ComPtr<ID3DBlob> vs_line;
  ComPtr<ID3DBlob> ps_sphere;
  ComPtr<ID3DBlob> ps_line;
  ComPtr<ID3DBlob> ps_highlight;
  ComPtr<ID3DBlob> vs_color;
  ComPtr<ID3DBlob> vs_billboard;
  ComPtr<ID3DBlob> ps_space_body;
  ComPtr<ID3DBlob> ps_space_emissive;
  ComPtr<ID3DBlob> ps_space_glow;
  ComPtr<ID3DBlob> ps_space_line;
  ComPtr<ID3DBlob> ps_space_ring;
  ComPtr<ID3DBlob> ps_space_point;
  if (!compile("VSMain", "vs_5_0", &vs, err)) {
    return false;
  }
  if (!compile("VSLine", "vs_5_0", &vs_line, err)) {
    return false;
  }
  if (!compile("PSSphere", "ps_5_0", &ps_sphere, err)) {
    return false;
  }
  if (!compile("PSLine", "ps_5_0", &ps_line, err)) {
    return false;
  }
  if (!compile("PSHighlight", "ps_5_0", &ps_highlight, err)) {
    return false;
  }
  if (!compile("VSColor", "vs_5_0", &vs_color, err)) {
    return false;
  }
  if (!compile("VSSpaceBillboard", "vs_5_0", &vs_billboard, err)) {
    return false;
  }
  if (!compile("PSSpaceBody", "ps_5_0", &ps_space_body, err)) {
    return false;
  }
  if (!compile("PSSpaceEmissive", "ps_5_0", &ps_space_emissive, err)) {
    return false;
  }
  if (!compile("PSSpaceGlow", "ps_5_0", &ps_space_glow, err)) {
    return false;
  }
  if (!compile("PSSpaceLine", "ps_5_0", &ps_space_line, err)) {
    return false;
  }
  if (!compile("PSSpaceRing", "ps_5_0", &ps_space_ring, err)) {
    return false;
  }
  if (!compile("PSSpacePoint", "ps_5_0", &ps_space_point, err)) {
    return false;
  }

  D3D12_INPUT_ELEMENT_DESC layout[] = {
      {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,
       D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
      {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12,
       D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
  };
  D3D12_INPUT_ELEMENT_DESC layout_color[] = {
      {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,
       D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
      {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12,
       D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
      {"COLOR", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 24,
       D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
  };

  auto fill_base = [&](D3D12_GRAPHICS_PIPELINE_STATE_DESC& pso) {
    std::memset(&pso, 0, sizeof(pso));
    pso.pRootSignature = root_.Get();
    pso.BlendState.RenderTarget[0].RenderTargetWriteMask =
        D3D12_COLOR_WRITE_ENABLE_ALL;
    pso.SampleMask = UINT_MAX;
    pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    pso.RasterizerState.DepthClipEnable = TRUE;
    pso.RasterizerState.FrontCounterClockwise = FALSE;
    pso.DepthStencilState.DepthEnable = TRUE;
    pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    pso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    pso.InputLayout = {layout, 2};
    pso.NumRenderTargets = 1;
    pso.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
    pso.DSVFormat = DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
    pso.SampleDesc.Count = 1;
  };

  D3D12_GRAPHICS_PIPELINE_STATE_DESC sphere{};
  fill_base(sphere);
  sphere.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
  sphere.PS = {ps_sphere->GetBufferPointer(), ps_sphere->GetBufferSize()};
  sphere.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
  // Mark Earth pixels in stencil so border lines cannot draw in the void.
  sphere.DepthStencilState.StencilEnable = TRUE;
  sphere.DepthStencilState.StencilReadMask = 0xff;
  sphere.DepthStencilState.StencilWriteMask = 0xff;
  sphere.DepthStencilState.FrontFace.StencilFunc = D3D12_COMPARISON_FUNC_ALWAYS;
  sphere.DepthStencilState.FrontFace.StencilDepthFailOp =
      D3D12_STENCIL_OP_KEEP;
  sphere.DepthStencilState.FrontFace.StencilPassOp = D3D12_STENCIL_OP_REPLACE;
  sphere.DepthStencilState.FrontFace.StencilFailOp = D3D12_STENCIL_OP_KEEP;
  sphere.DepthStencilState.BackFace = sphere.DepthStencilState.FrontFace;
  if (FAILED(device->CreateGraphicsPipelineState(&sphere,
                                                 IID_PPV_ARGS(&pso_sphere_)))) {
    return false;
  }

  D3D12_GRAPHICS_PIPELINE_STATE_DESC lines{};
  fill_base(lines);
  lines.VS = {vs_line->GetBufferPointer(), vs_line->GetBufferSize()};
  lines.PS = {ps_line->GetBufferPointer(), ps_line->GetBufferSize()};
  lines.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
  lines.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
  // Depth off: chords sit inside the sphere and would lose face borders to the
  // mesh. Stencil keeps strokes on the Earth disk; PSLine rejects far-side
  // source segments that freckle the silhouette.
  lines.DepthStencilState.DepthEnable = FALSE;
  lines.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
  lines.DepthStencilState.StencilEnable = TRUE;
  lines.DepthStencilState.StencilReadMask = 0xff;
  lines.DepthStencilState.StencilWriteMask = 0;
  lines.DepthStencilState.FrontFace.StencilFunc = D3D12_COMPARISON_FUNC_EQUAL;
  lines.DepthStencilState.FrontFace.StencilDepthFailOp = D3D12_STENCIL_OP_KEEP;
  lines.DepthStencilState.FrontFace.StencilPassOp = D3D12_STENCIL_OP_KEEP;
  lines.DepthStencilState.FrontFace.StencilFailOp = D3D12_STENCIL_OP_KEEP;
  lines.DepthStencilState.BackFace = lines.DepthStencilState.FrontFace;
  lines.RasterizerState.DepthBias = 0;
  lines.RasterizerState.SlopeScaledDepthBias = 0.f;
  if (FAILED(device->CreateGraphicsPipelineState(&lines,
                                                 IID_PPV_ARGS(&pso_lines_)))) {
    return false;
  }

  // Selection shell: translucent fill and opaque ribbon. Depth less-equal
  // with a small bias so the shell (r ~ 1.004..1.012) wins against the Earth
  // mesh and still loses to the sun, which is far closer. Stencil keeps the
  // larger shell from painting a halo past the limb. Depth write stays off so
  // fill and outline don't occlude each other — draw order does.
  D3D12_GRAPHICS_PIPELINE_STATE_DESC highlight = lines;
  highlight.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
  highlight.PS = {ps_highlight->GetBufferPointer(), ps_highlight->GetBufferSize()};
  highlight.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
  highlight.DepthStencilState.DepthEnable = TRUE;
  highlight.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
  highlight.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
  highlight.RasterizerState.DepthBias = -10000;
  highlight.RasterizerState.SlopeScaledDepthBias = -3.f;
  highlight.RasterizerState.DepthBiasClamp = 0.f;
  highlight.BlendState.RenderTarget[0].BlendEnable = TRUE;
  highlight.BlendState.RenderTarget[0].SrcBlend = D3D12_BLEND_SRC_ALPHA;
  highlight.BlendState.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
  highlight.BlendState.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
  highlight.BlendState.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
  highlight.BlendState.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
  highlight.BlendState.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
  highlight.BlendState.RenderTarget[0].RenderTargetWriteMask =
      D3D12_COLOR_WRITE_ENABLE_ALL;
  if (FAILED(device->CreateGraphicsPipelineState(
          &highlight, IID_PPV_ARGS(&pso_highlight_)))) {
    return false;
  }

  D3D12_GRAPHICS_PIPELINE_STATE_DESC space_body{};
  fill_base(space_body);
  space_body.VS = {vs_billboard->GetBufferPointer(),
                   vs_billboard->GetBufferSize()};
  space_body.PS = {ps_space_body->GetBufferPointer(),
                   ps_space_body->GetBufferSize()};
  space_body.InputLayout = {layout_color, 3};
  space_body.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
  if (FAILED(device->CreateGraphicsPipelineState(
          &space_body, IID_PPV_ARGS(&pso_space_body_)))) {
    return false;
  }

  D3D12_GRAPHICS_PIPELINE_STATE_DESC space_emissive = space_body;
  space_emissive.PS = {ps_space_emissive->GetBufferPointer(),
                       ps_space_emissive->GetBufferSize()};
  if (FAILED(device->CreateGraphicsPipelineState(
          &space_emissive, IID_PPV_ARGS(&pso_space_emissive_)))) {
    return false;
  }

  D3D12_GRAPHICS_PIPELINE_STATE_DESC space_glow = space_body;
  space_glow.PS = {ps_space_glow->GetBufferPointer(),
                   ps_space_glow->GetBufferSize()};
  space_glow.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
  space_glow.BlendState.RenderTarget[0].BlendEnable = TRUE;
  space_glow.BlendState.RenderTarget[0].SrcBlend = D3D12_BLEND_ONE;
  space_glow.BlendState.RenderTarget[0].DestBlend = D3D12_BLEND_ONE;
  space_glow.BlendState.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
  space_glow.BlendState.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
  space_glow.BlendState.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_ONE;
  space_glow.BlendState.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
  space_glow.BlendState.RenderTarget[0].RenderTargetWriteMask =
      D3D12_COLOR_WRITE_ENABLE_ALL;
  if (FAILED(device->CreateGraphicsPipelineState(
          &space_glow, IID_PPV_ARGS(&pso_space_glow_)))) {
    return false;
  }

  D3D12_GRAPHICS_PIPELINE_STATE_DESC space_line{};
  fill_base(space_line);
  space_line.VS = {vs_color->GetBufferPointer(), vs_color->GetBufferSize()};
  space_line.PS = {ps_space_line->GetBufferPointer(),
                   ps_space_line->GetBufferSize()};
  space_line.InputLayout = {layout_color, 3};
  space_line.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
  space_line.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
  if (FAILED(device->CreateGraphicsPipelineState(
          &space_line, IID_PPV_ARGS(&pso_space_line_)))) {
    return false;
  }

  // Saturn ring annulus: real 3D triangles depth-tested against sphere impostors.
  D3D12_GRAPHICS_PIPELINE_STATE_DESC space_ring{};
  fill_base(space_ring);
  space_ring.VS = {vs_color->GetBufferPointer(), vs_color->GetBufferSize()};
  space_ring.PS = {ps_space_ring->GetBufferPointer(),
                   ps_space_ring->GetBufferSize()};
  space_ring.InputLayout = {layout_color, 3};
  space_ring.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
  space_ring.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
  if (FAILED(device->CreateGraphicsPipelineState(
          &space_ring, IID_PPV_ARGS(&pso_space_ring_)))) {
    return false;
  }

  D3D12_GRAPHICS_PIPELINE_STATE_DESC space_point{};
  fill_base(space_point);
  space_point.VS = {vs_color->GetBufferPointer(), vs_color->GetBufferSize()};
  space_point.PS = {ps_space_point->GetBufferPointer(),
                    ps_space_point->GetBufferSize()};
  space_point.InputLayout = {layout_color, 3};
  space_point.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
  space_point.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
  if (FAILED(device->CreateGraphicsPipelineState(
          &space_point, IID_PPV_ARGS(&pso_space_point_)))) {
    return false;
  }
  return true;
}

bool GlobeGpu::create_depth(ID3D12Device* device, int width, int height) {
  if (width <= 0 || height <= 0) {
    return false;
  }
  if (depth_ && depth_w_ == width && depth_h_ == height) {
    return true;
  }
  depth_.Reset();
  depth_w_ = width;
  depth_h_ = height;

  // Typeless resource + typed DSV: required for D32S8 on many D3D12 devices.
  D3D12_CLEAR_VALUE clear{};
  clear.Format = DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
  clear.DepthStencil.Depth = 1.f;
  clear.DepthStencil.Stencil = 0;

  D3D12_HEAP_PROPERTIES heap{};
  heap.Type = D3D12_HEAP_TYPE_DEFAULT;
  D3D12_RESOURCE_DESC desc{};
  desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
  desc.Width = static_cast<UINT64>(width);
  desc.Height = static_cast<UINT>(height);
  desc.DepthOrArraySize = 1;
  desc.MipLevels = 1;
  desc.Format = DXGI_FORMAT_R32G8X24_TYPELESS;
  desc.SampleDesc.Count = 1;
  desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

  if (FAILED(device->CreateCommittedResource(
          &heap, D3D12_HEAP_FLAG_NONE, &desc,
          D3D12_RESOURCE_STATE_DEPTH_WRITE, &clear, IID_PPV_ARGS(&depth_)))) {
    return false;
  }
  D3D12_DEPTH_STENCIL_VIEW_DESC dsv{};
  dsv.Format = DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
  dsv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
  device->CreateDepthStencilView(
      depth_.Get(), &dsv, dsv_heap_->GetCPUDescriptorHandleForHeapStart());
  return true;
}

void GlobeGpu::resize(ID3D12Device* device, int width, int height) {
  if (!ready_ || !device) {
    return;
  }
  (void)create_depth(device, width, height);
}

bool GlobeGpu::upload_mesh(ID3D12Device* device,
                           ID3D12GraphicsCommandList* list,
                           ID3D12CommandQueue* queue, GpuMesh& mesh,
                           const void* vb_data, UINT vb_bytes,
                           const void* ib_data, UINT ib_bytes,
                           UINT index_count, UINT stride) {
  (void)queue;
  if (!device || !list || vb_bytes == 0 || ib_bytes == 0 || index_count == 0 ||
      stride == 0) {
    mesh = {};
    return false;
  }

  mesh = {};
  mesh.vb_bytes = vb_bytes;
  mesh.ib_bytes = ib_bytes;
  mesh.index_count = index_count;
  mesh.stride = stride;

  D3D12_HEAP_PROPERTIES upload_heap{};
  upload_heap.Type = D3D12_HEAP_TYPE_UPLOAD;
  D3D12_HEAP_PROPERTIES default_heap{};
  default_heap.Type = D3D12_HEAP_TYPE_DEFAULT;

  D3D12_RESOURCE_DESC vb_desc{};
  vb_desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  vb_desc.Width = vb_bytes;
  vb_desc.Height = 1;
  vb_desc.DepthOrArraySize = 1;
  vb_desc.MipLevels = 1;
  vb_desc.SampleDesc.Count = 1;
  vb_desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

  D3D12_RESOURCE_DESC ib_desc = vb_desc;
  ib_desc.Width = ib_bytes;

  if (FAILED(device->CreateCommittedResource(
          &default_heap, D3D12_HEAP_FLAG_NONE, &vb_desc,
          D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&mesh.vb)))) {
    return false;
  }
  if (FAILED(device->CreateCommittedResource(
          &default_heap, D3D12_HEAP_FLAG_NONE, &ib_desc,
          D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&mesh.ib)))) {
    return false;
  }

  const UINT64 upload_bytes =
      static_cast<UINT64>(vb_bytes) + static_cast<UINT64>(ib_bytes);
  D3D12_RESOURCE_DESC up_desc = vb_desc;
  up_desc.Width = upload_bytes;
  if (FAILED(device->CreateCommittedResource(
          &upload_heap, D3D12_HEAP_FLAG_NONE, &up_desc,
          D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
          IID_PPV_ARGS(&mesh.upload)))) {
    return false;
  }

  void* mapped = nullptr;
  if (FAILED(mesh.upload->Map(0, nullptr, &mapped))) {
    return false;
  }
  auto* bytes = static_cast<std::uint8_t*>(mapped);
  std::memcpy(bytes, vb_data, vb_bytes);
  std::memcpy(bytes + vb_bytes, ib_data, ib_bytes);
  mesh.upload->Unmap(0, nullptr);

  list->CopyBufferRegion(mesh.vb.Get(), 0, mesh.upload.Get(), 0, vb_bytes);
  list->CopyBufferRegion(mesh.ib.Get(), 0, mesh.upload.Get(), vb_bytes,
                         ib_bytes);

  D3D12_RESOURCE_BARRIER barriers[2]{};
  barriers[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  barriers[0].Transition.pResource = mesh.vb.Get();
  barriers[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
  barriers[0].Transition.StateAfter =
      D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER;
  barriers[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
  barriers[1] = barriers[0];
  barriers[1].Transition.pResource = mesh.ib.Get();
  barriers[1].Transition.StateAfter = D3D12_RESOURCE_STATE_INDEX_BUFFER;
  list->ResourceBarrier(2, barriers);

  mesh.vbv.BufferLocation = mesh.vb->GetGPUVirtualAddress();
  mesh.vbv.StrideInBytes = stride;
  mesh.vbv.SizeInBytes = vb_bytes;
  mesh.ibv.BufferLocation = mesh.ib->GetGPUVirtualAddress();
  mesh.ibv.Format = DXGI_FORMAT_R32_UINT;
  mesh.ibv.SizeInBytes = ib_bytes;
  return true;
}

bool GlobeGpu::upload_points(ID3D12Device* device,
                             ID3D12GraphicsCommandList* list,
                             ID3D12CommandQueue* queue, GpuMesh& mesh,
                             const void* vb_data, UINT vb_bytes,
                             UINT vertex_count, UINT stride) {
  (void)queue;
  if (!device || !list || vb_bytes == 0 || vertex_count == 0 || stride == 0) {
    mesh = {};
    return false;
  }
  mesh = {};
  mesh.vb_bytes = vb_bytes;
  mesh.vertex_count = vertex_count;
  mesh.stride = stride;

  D3D12_HEAP_PROPERTIES upload_heap{};
  upload_heap.Type = D3D12_HEAP_TYPE_UPLOAD;
  D3D12_HEAP_PROPERTIES default_heap{};
  default_heap.Type = D3D12_HEAP_TYPE_DEFAULT;

  D3D12_RESOURCE_DESC vb_desc{};
  vb_desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  vb_desc.Width = vb_bytes;
  vb_desc.Height = 1;
  vb_desc.DepthOrArraySize = 1;
  vb_desc.MipLevels = 1;
  vb_desc.SampleDesc.Count = 1;
  vb_desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

  if (FAILED(device->CreateCommittedResource(
          &default_heap, D3D12_HEAP_FLAG_NONE, &vb_desc,
          D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&mesh.vb)))) {
    return false;
  }
  if (FAILED(device->CreateCommittedResource(
          &upload_heap, D3D12_HEAP_FLAG_NONE, &vb_desc,
          D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
          IID_PPV_ARGS(&mesh.upload)))) {
    return false;
  }
  void* mapped = nullptr;
  if (FAILED(mesh.upload->Map(0, nullptr, &mapped))) {
    return false;
  }
  std::memcpy(mapped, vb_data, vb_bytes);
  mesh.upload->Unmap(0, nullptr);
  list->CopyBufferRegion(mesh.vb.Get(), 0, mesh.upload.Get(), 0, vb_bytes);

  D3D12_RESOURCE_BARRIER barrier{};
  barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  barrier.Transition.pResource = mesh.vb.Get();
  barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
  barrier.Transition.StateAfter =
      D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER;
  barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
  list->ResourceBarrier(1, &barrier);

  mesh.vbv.BufferLocation = mesh.vb->GetGPUVirtualAddress();
  mesh.vbv.StrideInBytes = stride;
  mesh.vbv.SizeInBytes = vb_bytes;
  return true;
}

void GlobeGpu::set_sphere(ID3D12Device* device,
                          ID3D12GraphicsCommandList* upload_list,
                          ID3D12CommandQueue* queue,
                          std::span<const GlobeGpuVertex> vertices,
                          std::span<const std::uint32_t> indices) {
  upload_mesh(device, upload_list, queue, sphere_, vertices.data(),
              static_cast<UINT>(vertices.size() * sizeof(GlobeGpuVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuVertex));
}

void GlobeGpu::set_border_lines(ID3D12Device* device,
                                ID3D12GraphicsCommandList* upload_list,
                                ID3D12CommandQueue* queue,
                                std::span<const GlobeGpuVertex> positions,
                                std::span<const std::uint32_t> indices) {
  upload_mesh(device, upload_list, queue, borders_, positions.data(),
              static_cast<UINT>(positions.size() * sizeof(GlobeGpuVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuVertex));
}

void GlobeGpu::set_adm1_lines(ID3D12Device* device,
                              ID3D12GraphicsCommandList* upload_list,
                              ID3D12CommandQueue* queue,
                              std::span<const GlobeGpuVertex> positions,
                              std::span<const std::uint32_t> indices) {
  upload_mesh(device, upload_list, queue, adm1_, positions.data(),
              static_cast<UINT>(positions.size() * sizeof(GlobeGpuVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuVertex));
}

void GlobeGpu::set_country_hl_lines(ID3D12Device* device,
                                    ID3D12GraphicsCommandList* upload_list,
                                    ID3D12CommandQueue* queue,
                                    std::span<const GlobeGpuVertex> positions,
                                    std::span<const std::uint32_t> indices) {
  // Triangle ribbon (not a line list). Drawn with PSHighlight.
  upload_mesh(device, upload_list, queue, country_hl_, positions.data(),
              static_cast<UINT>(positions.size() * sizeof(GlobeGpuVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuVertex));
}

void GlobeGpu::set_region_hl_lines(ID3D12Device* device,
                                   ID3D12GraphicsCommandList* upload_list,
                                   ID3D12CommandQueue* queue,
                                   std::span<const GlobeGpuVertex> positions,
                                   std::span<const std::uint32_t> indices) {
  upload_mesh(device, upload_list, queue, region_hl_, positions.data(),
              static_cast<UINT>(positions.size() * sizeof(GlobeGpuVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuVertex));
}

void GlobeGpu::set_country_fill(ID3D12Device* device,
                                ID3D12GraphicsCommandList* upload_list,
                                ID3D12CommandQueue* queue,
                                std::span<const GlobeGpuVertex> positions,
                                std::span<const std::uint32_t> indices) {
  upload_mesh(device, upload_list, queue, country_fill_, positions.data(),
              static_cast<UINT>(positions.size() * sizeof(GlobeGpuVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuVertex));
}

void GlobeGpu::set_region_fill(ID3D12Device* device,
                               ID3D12GraphicsCommandList* upload_list,
                               ID3D12CommandQueue* queue,
                               std::span<const GlobeGpuVertex> positions,
                               std::span<const std::uint32_t> indices) {
  upload_mesh(device, upload_list, queue, region_fill_, positions.data(),
              static_cast<UINT>(positions.size() * sizeof(GlobeGpuVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuVertex));
}

void GlobeGpu::set_player_hl_lines(ID3D12Device* device,
                                   ID3D12GraphicsCommandList* upload_list,
                                   ID3D12CommandQueue* queue,
                                   std::span<const GlobeGpuVertex> positions,
                                   std::span<const std::uint32_t> indices) {
  upload_mesh(device, upload_list, queue, player_hl_, positions.data(),
              static_cast<UINT>(positions.size() * sizeof(GlobeGpuVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuVertex));
}

void GlobeGpu::set_player_fill(ID3D12Device* device,
                               ID3D12GraphicsCommandList* upload_list,
                               ID3D12CommandQueue* queue,
                               std::span<const GlobeGpuVertex> positions,
                               std::span<const std::uint32_t> indices) {
  upload_mesh(device, upload_list, queue, player_fill_, positions.data(),
              static_cast<UINT>(positions.size() * sizeof(GlobeGpuVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuVertex));
}

void GlobeGpu::clear_player_hl() { player_hl_.index_count = 0; }
void GlobeGpu::clear_player_fill() { player_fill_.index_count = 0; }

void GlobeGpu::clear_country_hl() { country_hl_.index_count = 0; }
void GlobeGpu::clear_region_hl() { region_hl_.index_count = 0; }
void GlobeGpu::clear_country_fill() { country_fill_.index_count = 0; }
void GlobeGpu::clear_region_fill() { region_fill_.index_count = 0; }

void GlobeGpu::set_space_stars(ID3D12Device* device,
                               ID3D12GraphicsCommandList* upload_list,
                               ID3D12CommandQueue* queue,
                               std::span<const GlobeGpuColorVertex> points) {
  upload_points(device, upload_list, queue, space_stars_, points.data(),
                static_cast<UINT>(points.size() * sizeof(GlobeGpuColorVertex)),
                static_cast<UINT>(points.size()), sizeof(GlobeGpuColorVertex));
}

void GlobeGpu::set_space_orbits(ID3D12Device* device,
                                ID3D12GraphicsCommandList* upload_list,
                                ID3D12CommandQueue* queue,
                                std::span<const GlobeGpuColorVertex> vertices,
                                std::span<const std::uint32_t> indices) {
  upload_mesh(device, upload_list, queue, space_orbits_, vertices.data(),
              static_cast<UINT>(vertices.size() * sizeof(GlobeGpuColorVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuColorVertex));
}

void GlobeGpu::clear_space_orbits() { space_orbits_.index_count = 0; }

void GlobeGpu::release_staging() {
  for (GpuMesh* mesh :
       {&sphere_, &borders_, &adm1_, &country_hl_, &region_hl_, &country_fill_,
        &region_fill_, &player_hl_, &player_fill_, &space_stars_, &space_orbits_, &space_sun_,
        &space_sun_glow_, &space_bodies_, &space_rings_}) {
    mesh->upload.Reset();
  }
}

void GlobeGpu::set_space_sun(ID3D12Device* device,
                             ID3D12GraphicsCommandList* upload_list,
                             ID3D12CommandQueue* queue,
                             std::span<const GlobeGpuColorVertex> vertices,
                             std::span<const std::uint32_t> indices) {
  upload_mesh(device, upload_list, queue, space_sun_, vertices.data(),
              static_cast<UINT>(vertices.size() * sizeof(GlobeGpuColorVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuColorVertex));
}

void GlobeGpu::set_space_sun_glow(ID3D12Device* device,
                                  ID3D12GraphicsCommandList* upload_list,
                                  ID3D12CommandQueue* queue,
                                  std::span<const GlobeGpuColorVertex> vertices,
                                  std::span<const std::uint32_t> indices) {
  upload_mesh(device, upload_list, queue, space_sun_glow_, vertices.data(),
              static_cast<UINT>(vertices.size() * sizeof(GlobeGpuColorVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuColorVertex));
}

void GlobeGpu::set_space_bodies(ID3D12Device* device,
                                ID3D12GraphicsCommandList* upload_list,
                                ID3D12CommandQueue* queue,
                                std::span<const GlobeGpuColorVertex> vertices,
                                std::span<const std::uint32_t> indices) {
  upload_mesh(device, upload_list, queue, space_bodies_, vertices.data(),
              static_cast<UINT>(vertices.size() * sizeof(GlobeGpuColorVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuColorVertex));
}

void GlobeGpu::set_space_rings(ID3D12Device* device,
                               ID3D12GraphicsCommandList* upload_list,
                               ID3D12CommandQueue* queue,
                               std::span<const GlobeGpuColorVertex> vertices,
                               std::span<const std::uint32_t> indices) {
  upload_mesh(device, upload_list, queue, space_rings_, vertices.data(),
              static_cast<UINT>(vertices.size() * sizeof(GlobeGpuColorVertex)),
              indices.data(),
              static_cast<UINT>(indices.size() * sizeof(std::uint32_t)),
              static_cast<UINT>(indices.size()), sizeof(GlobeGpuColorVertex));
}

void GlobeGpu::record(ID3D12GraphicsCommandList* cmd,
                      D3D12_CPU_DESCRIPTOR_HANDLE rtv, int width, int height,
                      const GlobeGpuConstants& constants, bool draw_adm1,
                      bool clear_color) {
  if (!ready_ || !cmd || !depth_ || width <= 0 || height <= 0 || !cb_mapped_) {
    return;
  }

  struct alignas(256) Packed {
    float view_proj[16];
    float eye[3];
    float radius_sq;
    float light[3];
    float ambient;
    float albedo[3];
    float limb;
    float line_color[4];
    float center[3];
    float front_eps;
    float sun_pos[3];
    float pad_sun;
  } packed{};
  std::memcpy(packed.view_proj, constants.view_proj, sizeof(packed.view_proj));
  std::memcpy(packed.eye, constants.eye, sizeof(packed.eye));
  packed.radius_sq = constants.radius_sq;
  std::memcpy(packed.light, constants.light_dir, sizeof(packed.light));
  packed.ambient = constants.ambient;
  std::memcpy(packed.albedo, constants.albedo, sizeof(packed.albedo));
  packed.limb = constants.limb_strength;
  std::memcpy(packed.line_color, constants.line_color,
              sizeof(packed.line_color));
  std::memcpy(packed.center, constants.center, sizeof(packed.center));
  packed.front_eps = constants.front_eps;
  std::memcpy(packed.sun_pos, constants.sun_pos, sizeof(packed.sun_pos));
  std::memcpy(cb_mapped_, &packed, sizeof(packed));

  D3D12_CPU_DESCRIPTOR_HANDLE dsv =
      dsv_heap_->GetCPUDescriptorHandleForHeapStart();
  cmd->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
  if (clear_color) {
    const float clear[4] = {0.024f, 0.031f, 0.055f, 1.f};  // deep space
    cmd->ClearRenderTargetView(rtv, clear, 0, nullptr);
  }
  cmd->ClearDepthStencilView(
      dsv, D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL, 1.f, 0, 0,
      nullptr);

  D3D12_VIEWPORT vp{};
  vp.Width = static_cast<float>(width);
  vp.Height = static_cast<float>(height);
  vp.MinDepth = 0.f;
  vp.MaxDepth = 1.f;
  cmd->RSSetViewports(1, &vp);
  D3D12_RECT scissor{0, 0, width, height};
  cmd->RSSetScissorRects(1, &scissor);

  cmd->SetGraphicsRootSignature(root_.Get());
  cmd->SetGraphicsRootConstantBufferView(0, cb_upload_->GetGPUVirtualAddress());

  // World-space backdrop first (depth-tested against Earth afterward).
  // Orbit path lines are intentionally never drawn.
  if (space_stars_.vertex_count > 0 && pso_space_point_) {
    cmd->SetPipelineState(pso_space_point_.Get());
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
    cmd->IASetVertexBuffers(0, 1, &space_stars_.vbv);
    cmd->DrawInstanced(space_stars_.vertex_count, 1, 0, 0);
  }
  // Bodies first so sphere-impostor depth is in the Z-buffer before rings.
  if (space_bodies_.index_count > 0 && pso_space_body_) {
    cmd->SetPipelineState(pso_space_body_.Get());
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->IASetVertexBuffers(0, 1, &space_bodies_.vbv);
    cmd->IASetIndexBuffer(&space_bodies_.ibv);
    cmd->DrawIndexedInstanced(space_bodies_.index_count, 1, 0, 0, 0);
  }
  if (space_rings_.index_count > 0 && pso_space_ring_) {
    cmd->SetPipelineState(pso_space_ring_.Get());
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->IASetVertexBuffers(0, 1, &space_rings_.vbv);
    cmd->IASetIndexBuffer(&space_rings_.ibv);
    cmd->DrawIndexedInstanced(space_rings_.index_count, 1, 0, 0, 0);
  }

  const float adm0[4] = {230.f / 255.f, 235.f / 255.f, 245.f / 255.f, 1.f};
  const float adm1c[4] = {130.f / 255.f, 145.f / 255.f, 160.f / 255.f, 1.f};
  // Match gsg::globe::k_country_outline_color / k_region_outline_color.
  const float country[4] = {1.f, 196.f / 255.f, 64.f / 255.f, 1.f};
  const float region[4] = {64.f / 255.f, 210.f / 255.f, 230.f / 255.f, 1.f};
  // Match gsg::globe::k_country_fill_tint / k_region_fill_tint.
  const float country_fill[4] = {1.f, 148.f / 255.f, 40.f / 255.f,
                                 140.f / 255.f};
  const float region_fill[4] = {64.f / 255.f, 210.f / 255.f, 230.f / 255.f,
                                110.f / 255.f};

  auto* slots = static_cast<std::uint8_t*>(cb_mapped_);
  auto write_slot = [&](int slot, const float color[4]) {
    Packed local = packed;
    std::memcpy(local.line_color, color, sizeof(float) * 4);
    std::memcpy(slots + static_cast<std::size_t>(slot) * 256u, &local,
                sizeof(Packed));
  };
  write_slot(0, adm0);
  write_slot(1, adm1c);
  write_slot(2, country);
  write_slot(3, region);
  write_slot(4, country_fill);
  write_slot(5, region_fill);
  // The player's country keeps its own teal tint, so it stays marked while a
  // target is selected in the amber click tint.
  const float player_fill[4] = {64.f / 255.f, 240.f / 255.f, 180.f / 255.f,
                                130.f / 255.f};
  const float player_line[4] = {120.f / 255.f, 255.f / 255.f, 200.f / 255.f,
                                1.f};
  write_slot(6, player_fill);
  write_slot(7, player_line);

  cmd->SetGraphicsRootConstantBufferView(0, cb_upload_->GetGPUVirtualAddress());
  cmd->OMSetStencilRef(1);
  if (sphere_.index_count > 0) {
    cmd->SetPipelineState(pso_sphere_.Get());
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->IASetVertexBuffers(0, 1, &sphere_.vbv);
    cmd->IASetIndexBuffer(&sphere_.ibv);
    cmd->DrawIndexedInstanced(sphere_.index_count, 1, 0, 0, 0);
  }

  // Sun after Earth: billboard is cleared of the limb, and sphere-impostor
  // depth keeps the warm disk from losing z-fights to globe mesh overdraw.
  if (space_sun_glow_.index_count > 0 && pso_space_glow_) {
    cmd->SetPipelineState(pso_space_glow_.Get());
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->IASetVertexBuffers(0, 1, &space_sun_glow_.vbv);
    cmd->IASetIndexBuffer(&space_sun_glow_.ibv);
    cmd->DrawIndexedInstanced(space_sun_glow_.index_count, 1, 0, 0, 0);
  }
  if (space_sun_.index_count > 0 && pso_space_emissive_) {
    cmd->SetPipelineState(pso_space_emissive_.Get());
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->IASetVertexBuffers(0, 1, &space_sun_.vbv);
    cmd->IASetIndexBuffer(&space_sun_.ibv);
    cmd->DrawIndexedInstanced(space_sun_.index_count, 1, 0, 0, 0);
  }

  auto draw_slot = [&](GpuMesh& mesh, int slot) {
    if (mesh.index_count == 0) {
      return;
    }
    cmd->SetGraphicsRootConstantBufferView(
        0, cb_upload_->GetGPUVirtualAddress() +
               static_cast<UINT64>(slot) * 256ull);
    cmd->SetPipelineState(pso_lines_.Get());
    cmd->OMSetStencilRef(1);
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_LINELIST);
    cmd->IASetVertexBuffers(0, 1, &mesh.vbv);
    cmd->IASetIndexBuffer(&mesh.ibv);
    cmd->DrawIndexedInstanced(mesh.index_count, 1, 0, 0, 0);
  };

  auto draw_hl_tris = [&](GpuMesh& mesh, int slot) {
    if (mesh.index_count == 0 || !pso_highlight_) {
      return;
    }
    cmd->SetGraphicsRootConstantBufferView(
        0, cb_upload_->GetGPUVirtualAddress() +
               static_cast<UINT64>(slot) * 256ull);
    cmd->SetPipelineState(pso_highlight_.Get());
    cmd->OMSetStencilRef(1);
    cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd->IASetVertexBuffers(0, 1, &mesh.vbv);
    cmd->IASetIndexBuffer(&mesh.ibv);
    cmd->DrawIndexedInstanced(mesh.index_count, 1, 0, 0, 0);
  };

  // Pale borders stay on PSLine (unit sphere). Selection is a shell drawn
  // after them: warm fill, then the thicker outline on top. Region follows
  // country so a selected first-level region still reads inside the tint.
  draw_slot(borders_, 0);
  if (draw_adm1) {
    draw_slot(adm1_, 1);
  }
  draw_hl_tris(player_fill_, 6);
  draw_hl_tris(country_fill_, 4);
  draw_hl_tris(region_fill_, 5);
  draw_hl_tris(player_hl_, 7);
  draw_hl_tris(country_hl_, 2);
  draw_hl_tris(region_hl_, 3);
}

}  // namespace gsg::render
