// Copies the multisampled HDR scene to the back buffer: exposure, a soft tonemapping
// curve, sRGB encoding and a little dither against banding in the sky.
// Each sample is tonemapped before averaging, so bright edges stay smooth. See post.hlsl.

cbuffer Post : register(b0) {
    float4 params;  // x exposure
};

Texture2DMS<float4> scene : register(t0);

float3 tonemap(float3 c) {
    c *= params.x;
    // Linear up to the knee, then a smooth shoulder towards 1 (keeps colours, compresses highlights).
    float3 knee = 0.62;
    float3 over = max(c - knee, 0.0);
    return min(c, knee) + (1.0 - knee) * (1.0 - exp(-over / (1.0 - knee)));
}

float3 to_srgb(float3 c) {
    c = saturate(c);
    return c <= 0.0031308 ? c * 12.92 : 1.055 * pow(c, 1.0 / 2.4) - 0.055;
}

float dither(float2 p) {
    return frac(sin(dot(p, float2(12.9898, 78.233))) * 43758.5453) - 0.5;
}

float4 vs_main(uint id : SV_VertexID) : SV_Position {
    float2 p = float2((id == 1) ? 3.0 : -1.0, (id == 2) ? 3.0 : -1.0);
    return float4(p, 0.0, 1.0);
}

float4 ps_main(float4 pos : SV_Position) : SV_Target {
    uint w, h, n;
    scene.GetDimensions(w, h, n);
    float3 c = 0.0;
    for (uint s = 0; s < n; s++) c += tonemap(scene.Load(int2(pos.xy), s).rgb);
    c /= (float)n;
    return float4(to_srgb(c) + dither(pos.xy) / 255.0, 1.0);
}
