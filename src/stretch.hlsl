// Enlarges a picture to the size of the output, with soft (bilinear) edges.
Texture2D<float4> picture : register(t0);
RWTexture2D<float4> result : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    float2 size, screen;
    picture.GetDimensions(size.x, size.y);
    result.GetDimensions(screen.x, screen.y);
    if (any(id.xy >= (uint2)screen)) return;
    const float2 position = (id.xy + 0.5) * size / screen - 0.5;
    const int2 first = floor(position), last = (int2)size - 1;
    const float2 part = position - first;
    const float3 a = picture[clamp(first, 0, last)].rgb, b = picture[clamp(first + int2(1, 0), 0, last)].rgb;
    const float3 c = picture[clamp(first + int2(0, 1), 0, last)].rgb, d = picture[clamp(first + 1, 0, last)].rgb;
    result[id.xy] = float4(lerp(lerp(a, b, part.x), lerp(c, d, part.x), part.y), 1);
}
