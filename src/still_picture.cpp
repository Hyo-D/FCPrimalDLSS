#include "still_picture.h"
#include "context_state.h"
#include "low_resolution.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace
{
    struct State
    {
        ComPtr<ID3D11Texture2D> photo;                 // the game's texture that was looked at last
        ComPtr<ID3D11Texture2D> ours;
        ComPtr<ID3D11ShaderResourceView> ours_view, before;
        Size ours_size;
        DXGI_FORMAT ours_format = DXGI_FORMAT_UNKNOWN;
        int looks = 0;
        bool use_ours = false;
    };
    State& s = *new State;  // never destroyed: DirectX may already be gone when the game closes

    bool is_blue_first(DXGI_FORMAT f) { return f == DXGI_FORMAT_B8G8R8A8_UNORM || f == DXGI_FORMAT_B8G8R8X8_UNORM || (f >= DXGI_FORMAT_B8G8R8A8_TYPELESS && f <= DXGI_FORMAT_B8G8R8X8_UNORM_SRGB); }
    bool is_red_first(DXGI_FORMAT f) { return f >= DXGI_FORMAT_R8G8B8A8_TYPELESS && f <= DXGI_FORMAT_R8G8B8A8_UNORM_SRGB; }
    bool is_srgb(DXGI_FORMAT f) { return f == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || f == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || f == DXGI_FORMAT_B8G8R8X8_UNORM_SRGB; }

    struct Pixels
    {
        UINT width = 0, height = 0;
        std::vector<BYTE> data;  // red, green, blue, unused
        const BYTE* at(UINT x, UINT y) const { return &data[((size_t)std::min(y, height - 1) * width + std::min(x, width - 1)) * 4]; }
    };

    // Slow, but only happens when the menu opens.
    bool read(ID3D11DeviceContext* context, ID3D11Texture2D* texture, Pixels& pixels)
    {
        D3D11_TEXTURE2D_DESC d;
        texture->GetDesc(&d);
        const bool swap = is_blue_first(d.Format);
        d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; d.MiscFlags = 0;
        ComPtr<ID3D11Device> device;
        ComPtr<ID3D11Texture2D> copy;
        context->GetDevice(&device);
        if (FAILED(device->CreateTexture2D(&d, nullptr, &copy))) return false;
        context->CopyResource(copy.Get(), texture);
        D3D11_MAPPED_SUBRESOURCE m;
        if (FAILED(context->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &m))) return false;
        pixels.width = d.Width;
        pixels.height = d.Height;
        pixels.data.resize((size_t)d.Width * d.Height * 4);
        for (UINT y = 0; y < d.Height; ++y) memcpy(&pixels.data[(size_t)y * d.Width * 4], (const BYTE*)m.pData + (size_t)y * m.RowPitch, (size_t)d.Width * 4);
        context->Unmap(copy.Get(), 0);
        if (swap) for (size_t i = 0; i < pixels.data.size(); i += 4) std::swap(pixels.data[i], pixels.data[i + 2]);
        return true;
    }

    // A small copy of the photo next to the log, to see what the game made. The newest one of this session.
    void save(const Pixels& p)
    {
        const UINT width = 640, height = 640 * p.height / p.width;
        BITMAPFILEHEADER file_header = {};
        BITMAPINFOHEADER header = { sizeof header, (LONG)width, -(LONG)height, 1, 32, BI_RGB };
        file_header.bfType = 0x4d42;
        file_header.bfOffBits = sizeof file_header + sizeof header;
        file_header.bfSize = file_header.bfOffBits + width * height * 4;
        FILE* file = nullptr;
        if (_wfopen_s(&file, (output_folder() + L"\\pause_photo.bmp").c_str(), L"wb") || !file) return;
        fwrite(&file_header, sizeof file_header, 1, file);
        fwrite(&header, sizeof header, 1, file);
        for (UINT y = 0; y < height; ++y)
            for (UINT x = 0; x < width; ++x)
            {
                const BYTE* c = p.at(x * p.width / width, y * p.height / height);
                const BYTE pixel[4] = { c[2], c[1], c[0], 255 };
                fwrite(pixel, 4, 1, file);
            }
        fclose(file);
    }

    // How much the colours of an area vary, 0..255.
    double variation(const Pixels& p, UINT left, UINT top, UINT right, UINT bottom)
    {
        double sum = 0, squares = 0;
        int count = 0;
        for (UINT y = top; y < bottom; y += 7)
            for (UINT x = left; x < right; x += 7, ++count) { const BYTE* c = p.at(x, y); const double v = (c[0] + c[1] + c[2]) / 3.0; sum += v; squares += v * v; }
        return count ? std::sqrt(std::max(0.0, squares / count - sum / count * sum / count)) : 0;
    }

    // Average difference between the photo's corner and the large picture, if the photo is "scale" times smaller.
    double difference(const Pixels& photo, const Pixels& large, Size corner, double scale)
    {
        const auto smooth = [](const Pixels& p, double x, double y, int c) {  // a few pixels together, small shifts must not matter
            double sum = 0;
            for (int j = -3; j <= 3; j += 2) for (int i = -3; i <= 3; i += 2) sum += p.at((UINT)std::max(0.0, x + i), (UINT)std::max(0.0, y + j))[c];
            return sum / 16;
        };
        double sum = 0;
        int count = 0;
        for (UINT y = 20; y + 20 < corner.height; y += 23)
            for (UINT x = 20; x + 20 < corner.width; x += 23)
                for (int c = 0; c < 3; ++c, ++count) sum += std::fabs(smooth(photo, x, y, c) - smooth(large, x * scale, y * scale, c));
        return count ? sum / count : 255;
    }

    bool create_ours(ID3D11DeviceContext* context, Size size, DXGI_FORMAT view_format)
    {
        if (s.ours_view && s.ours_size == size && s.ours_format == view_format) return true;
        s.ours_view.Reset();
        ComPtr<ID3D11Device> device;
        context->GetDevice(&device);
        const D3D11_TEXTURE2D_DESC d = { size.width, size.height, 1, 1, DXGI_FORMAT_R8G8B8A8_TYPELESS, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE };
        const CD3D11_SHADER_RESOURCE_VIEW_DESC v(D3D11_SRV_DIMENSION_TEXTURE2D, view_format, 0, 1);
        if (FAILED(device->CreateTexture2D(&d, nullptr, s.ours.ReleaseAndGetAddressOf())) || FAILED(device->CreateShaderResourceView(s.ours.Get(), &v, &s.ours_view))) return false;
        s.ours_size = size;
        s.ours_format = view_format;
        return true;
    }

    // Returns false if it should be looked at again in the next frame.
    bool look(ID3D11DeviceContext* context, ID3D11Texture2D* photo, Size size, DXGI_FORMAT view_format)
    {
        Pixels small_one, large_one;
        if (!read(context, photo, small_one)) return true;
        const Size corner = low_resolution_asked();
        const double inside = variation(small_one, 0, 0, corner.width, corner.height);
        const double right = variation(small_one, corner.width + 8, 0, size.width, size.height), below = variation(small_one, 0, corner.height + 8, size.width, size.height);
        if (inside <= 2 && right < 1 && below < 1) return false;  // still empty

        double as_small = 255, as_part = 255;
        ID3D11Texture2D* large = dlaa_last_large_picture();
        if (large && read(context, large, large_one) && large_one.width == size.width && large_one.height == size.height)
        {
            as_small = difference(small_one, large_one, corner, (double)size.width / corner.width);
            as_part = difference(small_one, large_one, corner, 1);
        }
        // Usually the rest is black. If it isn't, what is in the corner must look like our picture, only smaller.
        const bool in_corner = inside > 2 && ((right < 1 && below < 1) || (as_small < 12 && as_small < as_part * 0.7));
        // Also if the game cut a part out instead of taking the small picture. Otherwise the game changed the colours, or it
        // is another picture; then what is in the corner is enlarged.
        const bool same = std::min(as_small, as_part) < 12;
        if (in_corner && create_ours(context, size, view_format))
        {
            ComPtr<ID3D11DeviceContext1> context1;
            if (SUCCEEDED(context->QueryInterface(IID_PPV_ARGS(&context1))))
            {
                const SavedState saved(context1.Get());
                s.use_ours = same ? low_resolution_resize(context, large, s.ours.Get()) : low_resolution_resize(context, photo, s.ours.Get(), corner);
            }
        }
        static int times_logged = 0;
        if (times_logged++ < 12)
        {
            log_line("pause photo %ux%u: varies by %.1f in the corner, %.1f right, %.1f below; differs from DLSS by %.1f (small) %.1f (part): %s", size.width, size.height, inside, right, below,
                     as_small, as_part, !in_corner ? "left alone" : !s.use_ours ? "could not be replaced" : same ? "replaced by the last picture of DLSS" : "corner enlarged");
            save(small_one);
        }
        return true;
    }
}

void still_picture_forget()
{
    if (!s.photo) return;
    s.photo.Reset();
    s.use_ours = false;
    s.looks = 0;
}

void still_picture_before_draw(ID3D11DeviceContext* context)
{
    ComPtr<ID3D11ShaderResourceView> view;
    context->PSGetShaderResources(0, 1, &view);
    if (!view) return;
    ComPtr<ID3D11Resource> resource;
    ComPtr<ID3D11Texture2D> texture;
    view->GetResource(&resource);
    if (FAILED(resource.As(&texture))) return;
    D3D11_TEXTURE2D_DESC d;
    texture->GetDesc(&d);
    const Size screen = dlaa_screen();
    // As large as the screen, and made by the processor: the graphics card can't draw to it.
    if (d.Width != screen.width || d.Height != screen.height || d.BindFlags != D3D11_BIND_SHADER_RESOURCE || d.MipLevels != 1 || d.ArraySize != 1 || d.SampleDesc.Count != 1 ||
        !(is_blue_first(d.Format) || is_red_first(d.Format))) return;

    if (texture != s.photo)
    {
        still_picture_forget();
        s.photo = texture;
    }
    constexpr int DONE = 1000;
    if (s.looks < 30)
    {
        D3D11_SHADER_RESOURCE_VIEW_DESC v;
        view->GetDesc(&v);
        mod_is_drawing = true;
        s.looks = look(context, texture.Get(), screen, is_srgb(v.Format) ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM) ? DONE : s.looks + 1;
        mod_is_drawing = false;
    }
    if (!s.use_ours) return;
    s.before = view;
    context->PSSetShaderResources(0, 1, s.ours_view.GetAddressOf());
}

void still_picture_after_draw(ID3D11DeviceContext* context)
{
    if (!s.before) return;
    context->PSSetShaderResources(0, 1, s.before.GetAddressOf());
    s.before.Reset();
}
