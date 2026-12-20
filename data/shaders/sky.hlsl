// Procedural sky: a horizon-to-zenith gradient, a haze band, the sun's glow and its disc. Drawn
// after the opaque scene as a full-screen triangle at the far plane (reversed depth: z = 0), so it
// only covers pixels that no mesh touched.
//
// The Frame block and sky_color() must stay the same as in mesh.hlsl (the fog has to match the sky).

cbuffer Frame : register(b0) {
    float4x4 view_proj;
    float4x4 inv_view_proj;
    float4x4 shadow_vp[3];
    float4 camera_pos;
    float4 camera_fwd;
    float4 sun_dir;
    float4 sun_color;
    float4 sky_zenith;
    float4 sky_horizon;
    float4 ambient_sky;
    float4 ambient_ground;
    float4 fog;
    float4 cascade_far;
    float4 cascade_texel;
    float4 shadow_params;
    float4 canopy;          // x where the woods' canopy starts to rise, y where it is full, z height (m)
    float4 canopy_color;    // rgb: the far woods' average colour (linear), w 1 = use it
    float4 water_color;     // rgb: deep water (linear), w 1 = use it
};

struct PSIn {
    float4 pos : SV_Position;
    float2 ndc : TEXCOORD0;
};

float3 sky_color(float3 d, bool with_sun) {
    float y = d.y;
    float up = saturate(y);
    float3 c = lerp(sky_horizon.rgb, sky_zenith.rgb, pow(up, 0.4));
    c += sky_horizon.rgb * 0.10 * exp(-abs(y) * 14.0);
    float s = saturate(dot(d, sun_dir.xyz));
    c += sun_color.rgb * (0.035 * pow(s, 6.0) + 0.12 * pow(s, 48.0));
    if (with_sun) c += sun_color.rgb * 18.0 * smoothstep(sun_dir.w - 0.00004, sun_dir.w + 0.00004, s);
    return c;
}

PSIn vs_main(uint id : SV_VertexID) {
    PSIn o;
    float2 p = float2((id == 1) ? 3.0 : -1.0, (id == 2) ? 3.0 : -1.0);
    o.pos = float4(p, 0.0, 1.0);
    o.ndc = p;
    return o;
}

float4 ps_main(PSIn i) : SV_Target {
    float4 near_p = mul(inv_view_proj, float4(i.ndc, 1.0, 1.0));  // a point on the near plane
    float3 d = normalize(near_p.xyz / near_p.w - camera_pos.xyz);
    return float4(sky_color(d, true), 1.0);
}
