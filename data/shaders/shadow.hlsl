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

void ps_main() {}
