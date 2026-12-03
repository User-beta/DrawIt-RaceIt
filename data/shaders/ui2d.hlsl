// 2D interface shader: rounded rectangles, strokes, soft shadows, images and text, with analytic
// anti-aliasing from a signed distance in pixel units. Output is premultiplied alpha.

cbuffer Globals : register(b0) {
    float2 inv_screen;
    float2 pad;
};

Texture2D tex0 : register(t0);
SamplerState samp0 : register(s0);

struct VSIn {
    float2 pos : POSITION;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
    float2 local : TEXCOORD1;
    float4 shape : TEXCOORD2;   // half size x/y, corner radius, stroke width or blur
    float mode : TEXCOORD3;
};

struct PSIn {
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
    float2 local : TEXCOORD1;
    nointerpolation float4 shape : TEXCOORD2;
    nointerpolation float mode : TEXCOORD3;
};

PSIn vs_main(VSIn i) {
    PSIn o;
    o.pos = float4(i.pos.x * inv_screen.x * 2.0 - 1.0, 1.0 - i.pos.y * inv_screen.y * 2.0, 0.0, 1.0);
    o.uv = i.uv;
    o.color = i.color;
    o.local = i.local;
    o.shape = i.shape;
    o.mode = i.mode;
    return o;
}

float sd_round_rect(float2 p, float2 half_size, float r) {
    float2 q = abs(p) - half_size + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

float4 ps_main(PSIn i) : SV_Target {
    float4 c = i.color;
    int mode = (int)(i.mode + 0.5);
    if (mode == 0) {  // image
        float4 t = tex0.Sample(samp0, i.uv);
        c *= t;
        return float4(c.rgb * c.a, c.a);
    }
    if (mode == 3) {  // text: coverage in the red channel, slightly boosted for small sizes
        float cov = tex0.Sample(samp0, i.uv).r;
        cov = saturate(cov * 1.08);
        float a = c.a * cov;
        return float4(c.rgb * a, a);
    }
    if (mode == 5) {  // solid triangles
        return float4(c.rgb * c.a, c.a);
    }
    float d = sd_round_rect(i.local, i.shape.xy, i.shape.z);
    float a = c.a;
    if (mode == 1) {
        a *= saturate(0.5 - d);
    } else if (mode == 2) {
        float s = i.shape.w;
        a *= saturate(0.5 - (abs(d + s * 0.5) - s * 0.5));
    } else {  // 4: soft shadow
        float blur = max(i.shape.w, 0.001);
        a *= 1.0 - smoothstep(-blur, blur, d);
    }
    return float4(c.rgb * a, a);
}
