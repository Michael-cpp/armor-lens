// Hand-written shaders for the three sokol backends used (D3D11 / Metal / OpenGL 4.1 core).
//
// Uniform block (vertex stage, slot 0): float4 vs_params[6]
//   [0..3] model-view-projection matrix columns
//   [4]    x: hovered group id (-1 = none), y: highlight strength, z: hovered legend key (-1 = none),
//          w: 1 = grey out every other legend key instead of highlighting the hovered one
//   [5]    xyz: light direction (world space)
//
// The mesh is drawn unindexed with a per-triangle (flat) normal, so lighting is computed in the
// vertex shader and the fragment shader only outputs the interpolated color.
#pragma once
#include "sokol_gfx.h"

namespace app {

struct VsParams {
    float mvp[16];   // column-major
    float params[4];
    float light[4];
};

// ------------------------------------------------------------------ GLSL 410 (Linux)
static const char* kMeshVsGlsl = R"(#version 410
uniform vec4 vs_params[6];
layout(location=0) in vec3 pos;
layout(location=1) in vec3 nrm;
layout(location=2) in vec3 col;
layout(location=3) in vec2 gid;  // x: group id, y: legend key
out vec3 v_col;
void main() {
    gl_Position = vs_params[0] * pos.x + vs_params[1] * pos.y + vs_params[2] * pos.z + vs_params[3];
    vec3 n = normalize(nrm);
    float shade = 0.35 + 0.65 * abs(dot(n, vs_params[5].xyz));
    bool key = abs(gid.y - vs_params[4].z) < 0.5;
    bool focus = vs_params[4].w > 0.5 && vs_params[4].z >= 0.0;  // focus mode: grey out the other keys
    float hi = (abs(gid.x - vs_params[4].x) < 0.5 || (!focus && key)) ? vs_params[4].y : 0.0;
    vec3 c = (focus && !key) ? vec3(0.20 + 0.16 * shade) : col * shade;
    v_col = mix(c, vec3(1.0), hi);
}
)";
static const char* kMeshFsGlsl = R"(#version 410
in vec3 v_col;
out vec4 frag_color;
void main() { frag_color = vec4(v_col, 1.0); }
)";
static const char* kLineVsGlsl = R"(#version 410
uniform vec4 vs_params[6];
layout(location=0) in vec3 pos;
void main() {
    gl_Position = vs_params[0] * pos.x + vs_params[1] * pos.y + vs_params[2] * pos.z + vs_params[3];
}
)";
static const char* kLineFsGlsl = R"(#version 410
out vec4 frag_color;
void main() { frag_color = vec4(0.0, 0.0, 0.0, 0.35); }
)";

// ------------------------------------------------------------------ HLSL (Windows, D3D11)
static const char* kMeshVsHlsl = R"(
cbuffer params : register(b0) { float4 vs_params[6]; };
struct vs_in { float3 pos : TEXCOORD0; float3 nrm : TEXCOORD1; float3 col : TEXCOORD2; float2 gid : TEXCOORD3; };
struct vs_out { float3 col : TEXCOORD0; float4 pos : SV_Position; };
vs_out main(vs_in i) {
    vs_out o;
    o.pos = vs_params[0] * i.pos.x + vs_params[1] * i.pos.y + vs_params[2] * i.pos.z + vs_params[3];
    float3 n = normalize(i.nrm);
    float shade = 0.35 + 0.65 * abs(dot(n, vs_params[5].xyz));
    bool key = abs(i.gid.y - vs_params[4].z) < 0.5;
    bool focus = vs_params[4].w > 0.5 && vs_params[4].z >= 0.0;  // focus mode: grey out the other keys
    float hi = (abs(i.gid.x - vs_params[4].x) < 0.5 || (!focus && key)) ? vs_params[4].y : 0.0;
    float3 c = (focus && !key) ? (0.20 + 0.16 * shade).xxx : i.col * shade;
    o.col = lerp(c, float3(1.0, 1.0, 1.0), hi);
    return o;
}
)";
static const char* kMeshFsHlsl = R"(
float4 main(float3 col : TEXCOORD0) : SV_Target0 { return float4(col, 1.0); }
)";
static const char* kLineVsHlsl = R"(
cbuffer params : register(b0) { float4 vs_params[6]; };
float4 main(float3 pos : TEXCOORD0) : SV_Position {
    return vs_params[0] * pos.x + vs_params[1] * pos.y + vs_params[2] * pos.z + vs_params[3];
}
)";
static const char* kLineFsHlsl = R"(
float4 main() : SV_Target0 { return float4(0.0, 0.0, 0.0, 0.35); }
)";

// ------------------------------------------------------------------ Metal Shading Language (macOS)
static const char* kMeshMsl = R"(
#include <metal_stdlib>
using namespace metal;
struct params_t { float4 vs_params[6]; };
struct vs_in { float3 pos [[attribute(0)]]; float3 nrm [[attribute(1)]]; float3 col [[attribute(2)]]; float2 gid [[attribute(3)]]; };
struct vs_out { float4 pos [[position]]; float3 col; };
vertex vs_out vs_main(vs_in i [[stage_in]], constant params_t& p [[buffer(0)]]) {
    vs_out o;
    o.pos = p.vs_params[0] * i.pos.x + p.vs_params[1] * i.pos.y + p.vs_params[2] * i.pos.z + p.vs_params[3];
    float3 n = normalize(i.nrm);
    float shade = 0.35 + 0.65 * abs(dot(n, p.vs_params[5].xyz));
    bool key = abs(i.gid.y - p.vs_params[4].z) < 0.5;
    bool focus = p.vs_params[4].w > 0.5 && p.vs_params[4].z >= 0.0;  // focus mode: grey out the other keys
    float hi = (abs(i.gid.x - p.vs_params[4].x) < 0.5 || (!focus && key)) ? p.vs_params[4].y : 0.0;
    float3 c = (focus && !key) ? float3(0.20 + 0.16 * shade) : i.col * shade;
    o.col = mix(c, float3(1.0), hi);
    return o;
}
fragment float4 fs_main(vs_out i [[stage_in]]) { return float4(i.col, 1.0); }
)";
static const char* kLineMsl = R"(
#include <metal_stdlib>
using namespace metal;
struct params_t { float4 vs_params[6]; };
struct vs_in { float3 pos [[attribute(0)]]; };
struct vs_out { float4 pos [[position]]; };
vertex vs_out vs_main(vs_in i [[stage_in]], constant params_t& p [[buffer(0)]]) {
    vs_out o;
    o.pos = p.vs_params[0] * i.pos.x + p.vs_params[1] * i.pos.y + p.vs_params[2] * i.pos.z + p.vs_params[3];
    return o;
}
fragment float4 fs_main() { return float4(0.0, 0.0, 0.0, 0.35); }
)";

inline void setUniformBlock(sg_shader_desc& d) {
    d.uniform_blocks[0].stage = SG_SHADERSTAGE_VERTEX;
    d.uniform_blocks[0].size = sizeof(VsParams);
    d.uniform_blocks[0].hlsl_register_b_n = 0;
    d.uniform_blocks[0].msl_buffer_n = 0;
    d.uniform_blocks[0].glsl_uniforms[0].type = SG_UNIFORMTYPE_FLOAT4;
    d.uniform_blocks[0].glsl_uniforms[0].array_count = 6;
    d.uniform_blocks[0].glsl_uniforms[0].glsl_name = "vs_params";
}

inline sg_shader makeMeshShader() {
    sg_shader_desc d = {};
    const char* names[] = {"pos", "nrm", "col", "gid"};
    for (int i = 0; i < 4; ++i) {
        d.attrs[i].base_type = SG_SHADERATTRBASETYPE_FLOAT;
        d.attrs[i].glsl_name = names[i];
        d.attrs[i].hlsl_sem_name = "TEXCOORD";
        d.attrs[i].hlsl_sem_index = (uint8_t)i;
    }
    setUniformBlock(d);
    switch (sg_query_backend()) {
    case SG_BACKEND_D3D11:
        d.vertex_func.source = kMeshVsHlsl; d.fragment_func.source = kMeshFsHlsl;
        break;
    case SG_BACKEND_METAL_MACOS:
        d.vertex_func.source = kMeshMsl; d.vertex_func.entry = "vs_main";
        d.fragment_func.source = kMeshMsl; d.fragment_func.entry = "fs_main";
        break;
    default:
        d.vertex_func.source = kMeshVsGlsl; d.fragment_func.source = kMeshFsGlsl;
        break;
    }
    d.label = "mesh-shader";
    return sg_make_shader(&d);
}

inline sg_shader makeLineShader() {
    sg_shader_desc d = {};
    d.attrs[0].base_type = SG_SHADERATTRBASETYPE_FLOAT;
    d.attrs[0].glsl_name = "pos";
    d.attrs[0].hlsl_sem_name = "TEXCOORD";
    d.attrs[0].hlsl_sem_index = 0;
    setUniformBlock(d);
    switch (sg_query_backend()) {
    case SG_BACKEND_D3D11:
        d.vertex_func.source = kLineVsHlsl; d.fragment_func.source = kLineFsHlsl;
        break;
    case SG_BACKEND_METAL_MACOS:
        d.vertex_func.source = kLineMsl; d.vertex_func.entry = "vs_main";
        d.fragment_func.source = kLineMsl; d.fragment_func.entry = "fs_main";
        break;
    default:
        d.vertex_func.source = kLineVsGlsl; d.fragment_func.source = kLineFsGlsl;
        break;
    }
    d.label = "line-shader";
    return sg_make_shader(&d);
}

}  // namespace app
