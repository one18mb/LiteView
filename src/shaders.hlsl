cbuffer Params : register(b0) {
    float4 gRect;         // 目标矩形 x, y, w, h（像素）
    float4 gViewportTex;  // 视口 w, h, 纹理 w, h
    float4 gMisc;         // mip 层数, 是否锐化, 0, 0
};

struct VSOut {
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
};

VSOut VSMain(uint id : SV_VertexID) {
    float2 corner = float2(id & 1, (id >> 1) & 1);
    float2 px = gRect.xy + corner * gRect.zw;
    float2 ndc = float2(px.x / gViewportTex.x * 2.0 - 1.0,
                        1.0 - px.y / gViewportTex.y * 2.0);
    VSOut o;
    o.pos = float4(ndc, 0.0, 1.0);
    o.uv = corner;
    return o;
}

Texture2D tex : register(t0);
SamplerState smp : register(s0);

float Cubic(float x) {
    x = abs(x);
    if (x < 1.0) return (1.5 * x - 2.5) * x * x + 1.0;
    if (x < 2.0) return ((-0.5 * x + 2.5) * x - 4.0) * x + 2.0;
    return 0.0;
}

float4 PSSmooth(VSOut i) : SV_Target {
    // 每屏幕像素覆盖多少源像素，据此选 mip 层
    float2 stepUV = max(abs(ddx(i.uv)), abs(ddy(i.uv)));
    float2 srcStep = stepUV * gViewportTex.zw;
    float lodF = log2(max(max(srcStep.x, srcStep.y), 1e-8));
    uint lod = (uint)clamp(floor(lodF), 0.0, max(gMisc.x - 1.0, 0.0));

    uint lw = 0, lh = 0, lvls = 0;
    tex.GetDimensions(lod, lw, lh, lvls);
    float2 levelSize = max(float2(lw, lh), 1.0);

    float2 coord = i.uv * levelSize - 0.5;
    float2 base = floor(coord);
    float2 f = coord - base;

    float4 acc = 0.0;
    [unroll] for (int y = -1; y <= 2; ++y) {
        float wy = Cubic(y - f.y);
        [unroll] for (int x = -1; x <= 2; ++x) {
            float wx = Cubic(x - f.x);
            float2 uv = (base + float2(x, y) + 0.5) / levelSize;
            acc += tex.SampleLevel(smp, uv, lod) * (wx * wy);
        }
    }
    acc = saturate(acc);
    acc.rgb = min(acc.rgb, acc.a);   // 预乘 alpha 不越界
    return acc;
}

float4 PSSharp(VSOut i) : SV_Target {
    return tex.SampleLevel(smp, i.uv, 0);
}
