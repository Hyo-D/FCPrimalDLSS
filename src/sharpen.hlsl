// Contrast adaptive sharpening after AMD's RCAS: each pixel is sharpened only as far as the result
// stays within the brightness of its four neighbours, so no bright or dark rims appear.
Texture2D<float4> picture : register(t0);
RWTexture2D<float4> result : register(u0);
cbuffer Settings : register(b0) { float strength; };

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint2 size;
    picture.GetDimensions(size.x, size.y);
    if (any(id.xy >= size)) return;
    const int2 p = id.xy, last = size - 1;
    const float3 e = picture[p].rgb;
    const float3 b = picture[clamp(p + int2(0, -1), 0, last)].rgb, d = picture[clamp(p + int2(-1, 0), 0, last)].rgb;
    const float3 f = picture[clamp(p + int2(1, 0), 0, last)].rgb, h = picture[clamp(p + int2(0, 1), 0, last)].rgb;
    const float3 low = min(min(b, d), min(f, h)), high = max(max(b, d), max(f, h));
    const float3 to_black = low / max(4 * high, 1e-4), to_white = (1 - high) / min(4 * low - 4, -1e-4);
    const float3 limit = max(-to_black, to_white);
    const float lobe = max(-0.1875, min(max(limit.r, max(limit.g, limit.b)), 0)) * strength;
    result[p] = float4(saturate((lobe * (b + d + f + h) + e) / (4 * lobe + 1)), 1);
}
