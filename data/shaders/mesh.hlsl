// Lit, textured 3D meshes: one sun with cascaded shadow maps, hemispheric ambient light, a sky
// reflection on shiny materials and distance fog that fades into the sky colour. Output is linear
// HDR colour; post.hlsl tonemaps it into the back buffer.
//
// The Frame block and sky_color() must stay the same as in sky.hlsl (the fog has to match the sky).

cbuffer Frame : register(b0) {
    float4x4 view_proj;
    float4x4 inv_view_proj;
    float4x4 shadow_vp[3];
    float4 camera_pos;      // xyz
    float4 camera_fwd;      // xyz, unit
    float4 sun_dir;         // xyz towards the sun, w = cosine of the sun disc radius
    float4 sun_color;       // rgb, intensity applied
    float4 sky_zenith;      // rgb, intensity applied
    float4 sky_horizon;     // rgb, intensity applied
    float4 ambient_sky;     // rgb, intensity applied
    float4 ambient_ground;  // rgb, intensity applied
    float4 fog;             // x density per metre, y exposure, z shadow strength
    float4 cascade_far;     // xyz view depth where each cascade ends, w = where shadows end
    float4 cascade_texel;   // xyz world size of one shadow texel per cascade
    float4 shadow_params;   // x cascade count, y 1 / shadow map size, z 1 / cascade count (atlas)
};

cbuffer Draw : register(b1) {
    float4x4 model;
    float4x4 normal_mat;    // inverse transpose of model
    float4 tint;            // linear rgb, a = opacity
    float4 material;        // x specular, y gloss exponent, z sky reflection, w large-scale variation
    float4 uv_params;       // x > 0: texture coordinates from world XZ times x (ground plane)
    float4 surface;         // x clear coat, y metallic flakes, z emission, w metalness
    float4 surface2;        // x opacity (see-through materials), y texture alpha as a specular mask
};

Texture2D albedo_tex : register(t0);
SamplerState albedo_samp : register(s0);
Texture2D shadow_tex : register(t1);
SamplerComparisonState shadow_samp : register(s1);

struct VSIn {
    float3 pos : POSITION;
    float3 normal : NORMAL;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
};

struct PSIn {
    float4 pos : SV_Position;
    float3 world : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float2 uv : TEXCOORD2;
    float4 color : COLOR0;  // rgb linear vertex colour x tint, a = ambient occlusion
};

float3 sky_color(float3 d, bool with_sun) {
    float y = d.y;
    float up = saturate(y);
    float3 c = lerp(sky_horizon.rgb, sky_zenith.rgb, pow(up, 0.4));
    // A brighter band just above the horizon, and the same haze below it (seen past the ground's end).
    c += sky_horizon.rgb * 0.10 * exp(-abs(y) * 14.0);
    float s = saturate(dot(d, sun_dir.xyz));
    c += sun_color.rgb * (0.035 * pow(s, 6.0) + 0.12 * pow(s, 48.0));
    if (with_sun) c += sun_color.rgb * 18.0 * smoothstep(sun_dir.w - 0.00004, sun_dir.w + 0.00004, s);
    return c;
}

PSIn vs_main(VSIn i) {
    PSIn o;
    float4 wp = mul(model, float4(i.pos, 1.0));
    o.pos = mul(view_proj, wp);
    o.world = wp.xyz;
    o.normal = mul((float3x3)normal_mat, i.normal);
    o.uv = i.uv;
    o.color = float4(pow(abs(i.color.rgb), 2.2) * tint.rgb, i.color.a);
    return o;
}

// Cheap value noise for large-scale variation on ground materials (breaks up texture repeats).
float hash2(float2 p) {
    p = frac(p * float2(0.1031, 0.1030));
    p += dot(p, p.yx + 33.33);
    return frac((p.x + p.y) * p.x);
}
float vnoise(float2 p) {
    float2 i = floor(p);
    float2 f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash2(i), b = hash2(i + float2(1, 0)), c = hash2(i + float2(0, 1)), d = hash2(i + float2(1, 1));
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

float shadow_factor(float3 wp, float3 n, float view_depth) {
    int count = (int)(shadow_params.x + 0.5);
    if (count == 0 || view_depth > cascade_far.w) return 1.0;
    int c = 0;
    if (view_depth > cascade_far.x) c = 1;
    if (view_depth > cascade_far.y) c = 2;
    if (c >= count) return 1.0;
    // Normal offset against acne on surfaces at grazing angles to the sun.
    float texel = cascade_texel[c];
    float ndl = saturate(dot(n, sun_dir.xyz));
    float3 p = wp + n * texel * (0.8 + 1.6 * (1.0 - ndl));
    float4 s = mul(shadow_vp[c], float4(p, 1.0));
    float2 uv = float2(s.x * 0.5 + 0.5, 0.5 - s.y * 0.5);
    float ts = shadow_params.y;
    uv = clamp(uv, ts * 2.0, 1.0 - ts * 2.0);  // keep the filter inside this cascade's tile
    uv.x = (uv.x + c) * shadow_params.z;
    float ref = s.z - 0.0004;
    float2 o = float2(ts * shadow_params.z, ts) * 0.75;
    float lit = shadow_tex.SampleCmpLevelZero(shadow_samp, uv + float2(-o.x, -o.y), ref);
    lit += shadow_tex.SampleCmpLevelZero(shadow_samp, uv + float2(o.x, -o.y), ref);
    lit += shadow_tex.SampleCmpLevelZero(shadow_samp, uv + float2(-o.x, o.y), ref);
    lit += shadow_tex.SampleCmpLevelZero(shadow_samp, uv + float2(o.x, o.y), ref);
    lit *= 0.25;
    float fade = saturate((cascade_far.w - view_depth) / (cascade_far.w * 0.15));
    return lerp(1.0, lit, fade);
}

// What a shiny car surface reflects: the sky above, a dark band of distant trees and stands at the
// horizon (varying around the compass, so reflections read as a real place), and the ground below.
float3 car_env(float3 r) {
    float3 sky = sky_color(normalize(float3(r.x, max(r.y, 0.0), r.z)), false);
    float az = atan2(r.z, r.x);
    float skyline = 0.03 + 0.035 * (0.5 + 0.5 * sin(az * 5.0 + sin(az * 3.0) * 1.7)) + 0.02 * (0.5 + 0.5 * sin(az * 23.0));
    float3 band = lerp(ambient_ground.rgb * 0.45, sky_horizon.rgb * 0.35, 0.35);
    float3 ground = ambient_ground.rgb * 0.75 + sky_horizon.rgb * 0.06;
    // A soft skyline edge: on coarse curved panels a razor-sharp one traces the triangles.
    float3 c = lerp(band, sky, smoothstep(skyline - 0.025, skyline + 0.025, r.y));
    c = lerp(ground, c, smoothstep(-0.03, 0.0, r.y));
    return c;
}

float4 ps_main(PSIn i, bool front : SV_IsFrontFace) : SV_Target {
    float3 to_cam = camera_pos.xyz - i.world;
    float dist = length(to_cam);
    float3 v = to_cam / max(dist, 1e-4);
    float3 n = normalize(i.normal);
    if (!front) n = -n;

    float2 uv = uv_params.x > 0.0 ? i.world.xz * uv_params.x : i.uv;
    float4 texel = albedo_tex.Sample(albedo_samp, uv);
    float3 base = texel.rgb;
    if (material.w > 0.0) {
        // Ground materials: mix in a second, larger and turned copy of the texture so that the
        // repeats do not line up into a visible grid in the distance.
        float2 uv2 = float2(uv.x * 0.80 - uv.y * 0.60, uv.x * 0.60 + uv.y * 0.80) * 0.237 + 0.31;
        base = lerp(base, albedo_tex.Sample(albedo_samp, uv2).rgb, 0.45);
    }
    base *= i.color.rgb;
    float ao = i.color.a;
    if (material.w > 0.0) {
        float m = vnoise(i.world.xz * 0.031) * 0.65 + vnoise(i.world.xz * 0.11 + 17.0) * 0.35;
        base *= 1.0 + (m - 0.5) * 2.0 * material.w;
    }

    float3 l = sun_dir.xyz;
    float ndl = saturate(dot(n, l));
    float view_depth = dot(i.world - camera_pos.xyz, camera_fwd.xyz);
    float sh = ndl > 0.0 ? shadow_factor(i.world, n, view_depth) : 0.0;
    sh = lerp(1.0, sh, fog.z);
    float3 h = normalize(l + v);
    float ndh = saturate(dot(n, h));
    float ndv = saturate(dot(n, v));
    float gloss = material.y;
    float spec = pow(ndh, gloss) * material.x * (gloss + 8.0) * 0.04;
    if (surface2.y > 0.0) spec *= lerp(1.0, texel.a * 1.6, surface2.y);

    float3 ambient = lerp(ambient_ground.rgb, ambient_sky.rgb, n.y * 0.5 + 0.5) * ao;
    float3 direct = sun_color.rgb * ndl * sh;
    float metal = surface.w;
    float3 spec_col = lerp(float3(1, 1, 1), base * 1.6 + 0.05, metal);
    float3 col = base * (ambient + direct) * (1.0 - metal * 0.75) + sun_color.rgb * spec_col * spec * ndl * sh;

    if (surface.y > 0.0) {
        // Metallic flakes: tiny mirrors tilted a little away from the surface normal.
        float flake = texel.a * surface.y;
        float sparkle = pow(ndh, 18.0) * flake * 2.2 + pow(ndh, 220.0) * flake * 9.0;
        col += base * sun_color.rgb * sparkle * ndl * sh;
    }

    float3 r = reflect(-v, n);
    if (surface.x > 0.0 || metal > 0.0) {
        float3 env = car_env(r) * lerp(0.25, 1.0, ao);
        // Metals reflect in their own colour; everything else through a clear coat (Fresnel).
        float fres = 0.04 + 0.96 * pow(1.0 - ndv, 5.0);
        float3 metal_refl = env * (base * 1.4 + 0.04);
        col = lerp(col, metal_refl, metal * 0.85);
        float k = surface.x * fres;
        col = col * (1.0 - k) + env * k;
        // The clear coat's sharp sun glint.
        float cc = pow(ndh, 900.0) * 908.0 * 0.04 * surface.x * 0.35;
        col += sun_color.rgb * cc * ndl * sh;
    } else if (material.z > 0.0) {
        float fres = pow(1.0 - ndv, 5.0);
        float3 env = sky_color(normalize(float3(r.x, max(r.y, 0.0), r.z)), false);
        env = lerp(ambient_ground.rgb * 0.6, env, saturate(r.y * 4.0 + 0.6));  // ground below the horizon
        // What is reflected is not also diffused: blend towards the reflection instead of adding.
        float k = material.z * (0.05 + 0.95 * fres) * lerp(0.4, 1.0, ao);
        col = lerp(col, env * lerp(0.6, 1.0, sh), k);
    }
    col += base * surface.z;

    float alpha = tint.a;
    if (surface2.x < 1.0) {
        // Glass: more opaque at grazing angles, where it reflects more.
        float fres = pow(1.0 - ndv, 4.0);
        alpha *= saturate(surface2.x + fres * 0.6);
    }

    float f = 1.0 - exp(-dist * fog.x);
    col = lerp(col, sky_color(-v, false), f);
    return float4(col, alpha);
}
