// Shadow map depth: only the position matters. The colour stage writes nothing (depth-only pass).

cbuffer Draw : register(b1) {
    float4x4 model;
    float4x4 normal_mat;
    float4 tint;
    float4 material;
    float4 uv_params;
    float4 surface;
    float4 surface2;
};

cbuffer Shadow : register(b2) {
    float4x4 light_vp;
};

float4 vs_main(float3 pos : POSITION) : SV_Position {
    return mul(light_vp, mul(model, float4(pos, 1.0)));
}

// Instanced meshes: see render3d::Instance and vs_inst in mesh.hlsl.
float4 vs_inst(float3 pos : POSITION, float4 ipos : TEXCOORD1, float2 iscale : TEXCOORD2) : SV_Position {
    float sn, cs;
    sincos(ipos.w, sn, cs);
    float3 p = float3(pos.x * iscale.x, pos.y * iscale.y, pos.z * iscale.x);
    float3 wp = float3(cs * p.x + sn * p.z, p.y, -sn * p.x + cs * p.z) + ipos.xyz;
    return mul(light_vp, float4(wp, 1.0));
}

void ps_main() {}
