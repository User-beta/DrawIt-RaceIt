// Dynamic resolution: stretches the tonemapped 3D view, drawn with fewer pixels into the top-left
// corner of a texture, over its place in the back buffer (bilinear).

cbuffer Upscale : register(b0) {
    float4 map;    // xy: texture uv per back buffer pixel, zw: back buffer position of the view's corner
    float4 limit;  // xy: largest uv that stays inside the drawn rectangle (half a texel in)
};

Texture2D<float4> view : register(t0);
SamplerState view_samp : register(s0);

float4 vs_main(uint id : SV_VertexID) : SV_Position {
    float2 p = float2((id == 1) ? 3.0 : -1.0, (id == 2) ? 3.0 : -1.0);
    return float4(p, 0.0, 1.0);
}

float4 ps_main(float4 pos : SV_Position) : SV_Target {
    float2 uv = min((pos.xy - map.zw) * map.xy, limit.xy);
    return float4(view.SampleLevel(view_samp, uv, 0).rgb, 1.0);
}
