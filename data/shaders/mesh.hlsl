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
    float4 fog;             // x density per metre, y exposure, z shadow strength, w height falloff (1/m)
    float4 cascade_far;     // xyz view depth where each cascade ends, w = where shadows end
    float4 cascade_texel;   // xyz world size of one shadow texel per cascade, w = time in seconds (water)
    float4 shadow_params;   // x cascade count, y 1 / shadow map size, z 1 / cascade count (atlas)
    float4 canopy;          // x where the woods' canopy starts to rise, y where it is full, z height (m)
    float4 canopy_color;    // rgb: the far woods' average colour (linear), w 1 = use it
    float4 water_color;     // rgb: deep water (linear), w 1 = use it
};

cbuffer Draw : register(b1) {
    float4x4 model;
    float4x4 normal_mat;    // inverse transpose of model
    float4 tint;            // linear rgb, a = opacity
    float4 material;        // x specular, y gloss exponent, z sky reflection, w large-scale variation
    float4 uv_params;       // x > 0: texture coordinates from world XZ times x (ground plane)
    float4 surface;         // x clear coat, y metallic flakes, z emission, w metalness
    float4 surface2;        // x opacity (see-through materials), y texture alpha as a specular mask,
                            // z 1 = terrain: uv_params = 1 / repeat (m) of grass, dirt, gravel, asphalt,
                            // w depth pull: metres towards the camera per metre of distance (draped meshes)
};

Texture2D albedo_tex : register(t0);
SamplerState albedo_samp : register(s0);
Texture2D shadow_tex : register(t1);
SamplerComparisonState shadow_samp : register(s1);
// Terrain only: the other ground textures (grass is albedo_tex).
Texture2D dirt_tex : register(t2);
Texture2D gravel_tex : register(t3);
Texture2D asphalt_tex : register(t4);

struct VSIn {
    float3 pos : POSITION;
    float3 normal : NORMAL;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
    float4 blend : COLOR1;  // terrain: weights of dirt, gravel, asphalt, water
};

struct PSIn {
    float4 pos : SV_Position;
    float3 world : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float2 uv : TEXCOORD2;
    float4 color : COLOR0;  // rgb linear vertex colour x tint, a = ambient occlusion
    float4 blend : COLOR1;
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

// Draped meshes (roads on the terrain): pulled a little towards the camera so the coarser far terrain
// patches do not cover them.
float4 pull(float4 wp) {
    if (surface2.w > 0.0) {
        float3 tc = camera_pos.xyz - wp.xyz;
        float d = length(tc);
        wp.xyz += tc / max(d, 1e-3) * min(d * 0.5, 0.03 + d * surface2.w);
    }
    return wp;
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

PSIn vs_main(VSIn i) {
    PSIn o;
    float4 wp = pull(mul(model, float4(i.pos, 1.0)));
    o.uv = i.uv;
    if (surface2.z > 0.5) {
        // Terrain: far woods rise into a canopy where the instanced trees end (u = share of woods,
        // v = share of needle trees). The pixel shader gets (risen share, needle share).
        float rise = 0.0;
        if (canopy.z > 0.0 && i.uv.x > 0.0) {
            float d = length(wp.xz - camera_pos.xz);
            rise = smoothstep(canopy.x, canopy.y, d) * saturate(i.uv.x * 1.6 - 0.3);
            wp.y += rise * canopy.z * (0.7 + 0.6 * vnoise(wp.xz * 0.043));
        }
        o.uv = float2(rise, i.uv.y);
    }
    o.pos = mul(view_proj, wp);
    o.world = wp.xyz;
    o.normal = mul((float3x3)normal_mat, i.normal);
    o.color = float4(pow(abs(i.color.rgb), 2.2) * tint.rgb, i.color.a);
    o.blend = i.blend;
    return o;
}

// Instanced meshes (trees): one record per copy, see render3d::Instance.
struct VSInstIn {
    float3 pos : POSITION;
    float3 normal : NORMAL;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
    float4 blend : COLOR1;   // r = 1 where the instance colour applies
    float4 ipos : TEXCOORD1; // xyz position, w yaw
    float2 iscale : TEXCOORD2; // x width (x and z), y height
    float4 icolor : COLOR2;
};

PSIn vs_inst(VSInstIn i) {
    PSIn o;
    float sn, cs;
    sincos(i.ipos.w, sn, cs);
    float3 p = float3(i.pos.x * i.iscale.x, i.pos.y * i.iscale.y, i.pos.z * i.iscale.x);
    float3 wp = float3(cs * p.x + sn * p.z, p.y, -sn * p.x + cs * p.z) + i.ipos.xyz;
    float3 n = float3(i.normal.x / i.iscale.x, i.normal.y / i.iscale.y, i.normal.z / i.iscale.x);
    o.normal = normalize(float3(cs * n.x + sn * n.z, n.y, -sn * n.x + cs * n.z));
    o.pos = mul(view_proj, float4(wp, 1.0));
    o.world = wp;
    o.uv = i.uv;
    float3 ic = lerp(float3(1, 1, 1), pow(abs(i.icolor.rgb), 2.2), i.blend.r);
    o.color = float4(pow(abs(i.color.rgb), 2.2) * ic * tint.rgb, i.color.a);
    o.blend = float4(0, 0, 0, 0);
    return o;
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
    bool terrain = surface2.z > 0.5;
    if (terrain) {
        // Land use: grass (above), dirt, gravel and asphalt mixed by the vertex weights.
        float2 wp = i.world.xz;
        float2 rot = float2(wp.x * 0.80 - wp.y * 0.60, wp.x * 0.60 + wp.y * 0.80) * 0.31;
        float4 b = i.blend;
        float3 d = lerp(dirt_tex.Sample(albedo_samp, wp * uv_params.y).rgb, dirt_tex.Sample(albedo_samp, rot * uv_params.y).rgb, 0.4);
        float3 gv = gravel_tex.Sample(albedo_samp, wp * uv_params.z).rgb;
        float3 a = lerp(asphalt_tex.Sample(albedo_samp, wp * uv_params.w).rgb, asphalt_tex.Sample(albedo_samp, rot * uv_params.w).rgb, 0.5);
        float wg = saturate(1.0 - b.r - b.g - b.b);
        base = base * wg + d * b.r + gv * b.g + a * b.b;
    }
    // Terrain colours are stored at a third of their linear value (terrain_mesh.cpp TERRAIN_GAIN_LIN).
    base *= i.color.rgb * (terrain ? 3.0 : 1.0);
    if (terrain && i.uv.x > 0.0) {
        // The canopy of far woods: dark crowns with lighter tops and gaps between them; needle trees
        // darker and bluer than broad leaves.
        float m = vnoise(i.world.xz * 0.085) * 0.55 + vnoise(i.world.xz * 0.29 + 5.0) * 0.45;
        float3 broad = float3(0.075, 0.140, 0.030), needle = float3(0.030, 0.062, 0.026);
        if (canopy_color.w > 0.0) {
            // The landscape's own colour: broad leaves a little lighter than needles.
            broad = canopy_color.rgb * 1.25;
            needle = canopy_color.rgb * 0.8;
        }
        // Stands of a few hundred metres: lighter beech among the spruce, darker and brighter patches.
        float st = vnoise(i.world.xz * 0.0065 + 3.0);
        float needles = saturate(i.uv.y + (st - 0.5) * 0.9);
        float3 crown = lerp(broad, needle, needles) * (0.55 + 0.9 * m) * (0.8 + 0.4 * vnoise(i.world.xz * 0.021 + 11.0));
        base = lerp(base, crown, saturate(i.uv.x * 1.25));
    }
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
        if (surface2.y > 0.0) k *= texel.a;  // only the masked part reflects (windows)
        col = lerp(col, env * lerp(0.6, 1.0, sh), k);
    }
    col += base * surface.z;

    // Water lies flat: on sloping ground (a stream's weight spread up the banks of a valley by the
    // vertex interpolation) it fades out instead of mirroring the sky as a pale smear.
    float water_w = terrain ? i.blend.a * smoothstep(0.90, 0.975, n.y) : 0.0;
    if (water_w > 0.0) {
        // Water: dark, a sky reflection that grows towards grazing angles, a sun glint.
        // Gentle waves: two layers of noise drifting in different directions.
        float t = cascade_texel.w;
        float2 w1 = i.world.xz * 0.35 + float2(t * 0.21, t * 0.13);
        float2 w2 = i.world.xz * 0.9 - float2(t * 0.17, -t * 0.29);
        // Far away the ripples are smaller than a pixel: they average out to a calmer surface, and the
        // sun's glitter fades (else streams on the far LODs flash as wide white ribbons).
        float near_w = 1.0 / (1.0 + dist * 0.004);
        float3 wn = normalize(float3(0.0, 1.0, 0.0) +
                              (float3(vnoise(w1) - 0.5, 0.0, vnoise(w1 + 9.0) - 0.5) * 0.07 +
                               float3(vnoise(w2 + 3.0) - 0.5, 0.0, vnoise(w2 + 21.0) - 0.5) * 0.04) * near_w);
        float wv = saturate(dot(wn, v));
        float fres = 0.02 + 0.98 * pow(1.0 - wv, 5.0);
        float3 wr = reflect(-v, wn);
        float3 env = sky_color(normalize(float3(wr.x, max(wr.y, 0.02), wr.z)), false);
        float3 deep = (water_color.w > 0.0 ? water_color.rgb : float3(0.010, 0.030, 0.040)) * (ambient_sky.rgb * 1.6 + sun_color.rgb * 0.12 * sh);
        // The reflection is capped (a hazy sky near the horizon is nearly white: grazing views of rivers
        // and harbours looked icy), and weaker where the water is only a part of the ground (thin streams
        // between vertices read as wet, dark ground rather than as bright ribbons).
        float3 wcol = lerp(deep, env, saturate(fres * 0.9 + 0.08) * 0.78 * lerp(0.45, 1.0, saturate(water_w * 1.6)));
        float glint = pow(saturate(dot(normalize(l + v), wn)), 300.0) * 4.0 * sh * near_w;
        wcol += sun_color.rgb * glint;
        col = lerp(col, wcol, water_w);
    }

    float alpha = tint.a;
    if (surface2.x < 1.0) {
        // Glass: more opaque at grazing angles, where it reflects more.
        float fres = pow(1.0 - ndv, 4.0);
        alpha *= saturate(surface2.x + fres * 0.6);
    }

    // Height fog: the density falls off upwards (exp(-k h)), integrated along the view ray, so far hills
    // and mountains stand out of a haze that is thicker in the valleys. fog.x is the density at world
    // height 0 (the start line): a camera high above it looks through thinner air.
    float dh = (i.world.y - camera_pos.y) * fog.w;
    float hf = abs(dh) > 1e-3 ? (1.0 - exp(-dh)) / dh : 1.0;
    float f = 1.0 - exp(-dist * fog.x * exp(-clamp(camera_pos.y * fog.w, -3.0, 30.0)) * hf);
    col = lerp(col, sky_color(-v, false), f);
    return float4(col, alpha);
}
