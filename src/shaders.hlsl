cbuffer Params : register(b0) {
    float4 gRect;      // 目标矩形 x, y, w, h（像素）
    float4 gViewport;  // 客户区 w, h, 0, 0
    float4 gLevel;     // 选中 mip 的 w, h, lod, 旋转（0..3）
};

struct VSOut {
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
};

VSOut VSMain(uint id : SV_VertexID) {
    float2 corner = float2(id & 1, (id >> 1) & 1);
    float2 px = gRect.xy + corner * gRect.zw;
    float2 ndc = float2(px.x / gViewport.x * 2.0 - 1.0,
                        1.0 - px.y / gViewport.y * 2.0);
    uint rot = (uint)gLevel.w;
    float2 uv = corner;
    if (rot == 1) uv = float2(corner.y, 1.0 - corner.x);          // 顺时针 90°
    else if (rot == 2) uv = float2(1.0 - corner.x, 1.0 - corner.y); // 180°
    else if (rot == 3) uv = float2(1.0 - corner.y, corner.x);      // 逆时针 90°
    VSOut o;
    o.pos = float4(ndc, 0.0, 1.0);
    o.uv = uv;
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
    // 层与层尺寸由 CPU 选定：这里不再做 ddx/ddy 与 GetDimensions
    float2 levelSize = max(gLevel.xy, 1.0);
    uint lod = (uint)gLevel.z;

    float2 coord = i.uv * levelSize - 0.5;
    float2 base = floor(coord);
    float2 f = coord - base;
    int2 baseI = (int2)base;
    int2 last = int2(levelSize) - 1;

    // 点采样取整 + CLAMP 边界，与原来 SampleLevel 取到的纹素完全一致
    float4 acc = 0.0;
    [unroll] for (int y = -1; y <= 2; ++y) {
        float wy = Cubic(y - f.y);
        [unroll] for (int x = -1; x <= 2; ++x) {
            float wx = Cubic(x - f.x);
            int2 p = clamp(baseI + int2(x, y), int2(0, 0), last);
            acc += tex.Load(int3(p, lod)) * (wx * wy);
        }
    }
    acc = saturate(acc);
    acc.rgb = min(acc.rgb, acc.a);   // 预乘 alpha 不越界
    return acc;
}

// 100%：屏幕像素与源像素一一对应，双三次权重退化为原位取值。
float4 PSExact(VSOut i) : SV_Target {
    int2 last = (int2)gLevel.xy - 1;
    int2 p = clamp((int2)floor(i.uv * gLevel.xy), int2(0, 0), last);
    float4 c = saturate(tex.Load(int3(p, 0)));
    c.rgb = min(c.rgb, c.a);
    return c;
}

float4 PSSharp(VSOut i) : SV_Target {
    return tex.SampleLevel(smp, i.uv, 0);
}
