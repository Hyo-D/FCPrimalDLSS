#include "low_resolution.h"
#include "context_state.h"
#include "stretch_shader.h"  // made from stretch.hlsl by build.bat
#include <cstdlib>

static Size asked;
static std::wstring profile;
static bool added = false;

Size low_resolution_asked() { return asked; }

Size low_resolution_for(int quality, Size screen)
{
    static const float SCALES[QUALITIES] = { 1, 1 / 1.5f, 1 / 1.724f, 0.5f };
    if (quality <= 0 || quality >= QUALITIES || !screen.width) return {};
    const auto scaled = [&](UINT size) { return (UINT)(size * SCALES[quality] / 4 + 0.5f) * 4; };  // the game halves its pictures twice
    return { scaled(screen.width), scaled(screen.height) };
}

// ---- The game's settings file ----

static bool read_file(const std::wstring& path, std::string& text)
{
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    const DWORD size = GetFileSize(file, nullptr);
    DWORD done = 0;
    if (size < 10000000) text.resize(size);
    const bool good = size && size < 10000000 && ReadFile(file, &text[0], size, &done, nullptr) && done == size;
    CloseHandle(file);
    return good;
}

// Writes a new file first and then swaps them, so there is never half a file.
static bool write_file(const std::wstring& path, const std::string& text)
{
    const std::wstring temporary = path + L".primal_dlaa";
    const HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD done = 0;
    const bool written = WriteFile(file, text.data(), (DWORD)text.size(), &done, nullptr) && done == text.size() && FlushFileBuffers(file);
    CloseHandle(file);
    if (written && MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
    DeleteFileW(temporary.c_str());
    return false;
}

static std::wstring find_profile()
{
    wchar_t path[MAX_PATH] = {};
    char other[MAX_PATH];
    if (test_value("PRIMAL_DLAA_TEST_PROFILE", other, MAX_PATH)) return std::wstring(other, other + strlen(other));  // plain letters only
    DWORD size = sizeof path;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders", L"Personal",
                     RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, path, &size) != ERROR_SUCCESS) return L"";
    return std::wstring(path) + L"\\My Games\\Far Cry Primal\\GamerProfile.xml";
}

// The opening tag <name ...>, without its brackets.
static bool find_tag(const std::string& text, const char* name, size_t& begin, size_t& end)
{
    begin = text.find(std::string("<") + name + " ");
    if (begin == std::string::npos) return false;
    end = text.find('>', begin);
    return end != std::string::npos;
}

static void remove_attribute(std::string& text, const char* tag, const char* name)
{
    size_t begin, end;
    if (!find_tag(text, tag, begin, end)) return;
    const size_t at = text.find(std::string(" ") + name + "=\"", begin);
    if (at == std::string::npos || at > end) return;
    const size_t value = text.find('"', at) + 1, close = text.find('"', value);
    if (close != std::string::npos && close < end) text.erase(at, close + 1 - at);
}

static UINT read_attribute(const std::string& text, const char* tag, const char* name)
{
    size_t begin, end;
    if (!find_tag(text, tag, begin, end)) return 0;
    const std::string start = std::string(" ") + name + "=\"";
    const size_t at = text.find(start, begin);
    return at == std::string::npos || at > end ? 0 : (UINT)atoi(text.c_str() + at + start.size());
}

static void remove_ours(std::string& text)
{
    for (const char* name : { "EnableSubResolution", "SubResolutionX", "SubResolutionY" }) remove_attribute(text, "RenderProfile", name);
}

void low_resolution_prepare()
{
    std::string text;
    profile = find_profile();
    if (profile.empty() || !read_file(profile, text))
    {
        if (settings().quality) log_line("DLSS: the game's GamerProfile.xml was not found, so it stays at full resolution");
        return;
    }
    const std::string before = text;
    remove_ours(text);

    // If the game never got to 300 frames in the last starts, something is wrong with the lower resolution.
    if (settings().quality && ++settings().dlss_starts > 4)
    {
        log_line("DLSS: the game didn't get far in the last %d starts, so it goes back to DLAA", settings().dlss_starts - 1);
        settings().quality = settings().dlss_starts = 0;
    }
    settings_save();

    const Size screen = { read_attribute(text, "VideoMode", "width"), read_attribute(text, "VideoMode", "height") };
    const Size size = low_resolution_for(settings().quality, screen);
    size_t begin, end;
    if (size.width && find_tag(text, "RenderProfile", begin, end))
    {
        const std::wstring backup = output_folder() + L"\\GamerProfile.backup.xml";
        if (GetFileAttributesW(backup.c_str()) == INVALID_FILE_ATTRIBUTES) write_file(backup, text);
        char ours[128];
        sprintf_s(ours, " EnableSubResolution=\"1\" SubResolutionX=\"%u\" SubResolutionY=\"%u\"", size.width, size.height);
        text.insert(begin + strlen("<RenderProfile"), ours);
        added = true;
    }
    if (text == before) { if (added) asked = size; return; }
    if (!write_file(profile, text)) { added = false; log_line("DLSS: the game's settings could not be written"); return; }
    if (added) { asked = size; log_line("DLSS: the game is told to draw %ux%u for a screen of %ux%u", size.width, size.height, screen.width, screen.height); }
}

void low_resolution_frame()
{
    if (settings().dlss_starts)
    {
        static int frames = 0;
        if (++frames == 300) { settings().dlss_starts = 0; settings_save(); }
    }
    if (!added) return;
    added = false;  // the game has read it
    std::string text;
    if (!read_file(profile, text)) return;
    const std::string before = text;
    remove_ours(text);
    if (text != before && !write_file(profile, text)) log_line("DLSS: the game's settings could not be cleaned up");
}

// ---- Enlarging without DLSS ----

bool low_resolution_resize(ID3D11DeviceContext* context, ID3D11Texture2D* small_picture, ID3D11Texture2D* screen, Size part)
{
    static ComPtr<ID3D11ComputeShader>& shader = *new ComPtr<ID3D11ComputeShader>;
    static ComPtr<ID3D11Texture2D>& input = *new ComPtr<ID3D11Texture2D>, &output = *new ComPtr<ID3D11Texture2D>;
    static ComPtr<ID3D11ShaderResourceView>& input_view = *new ComPtr<ID3D11ShaderResourceView>;
    static ComPtr<ID3D11UnorderedAccessView>& output_view = *new ComPtr<ID3D11UnorderedAccessView>;
    static Size input_size, output_size;
    static DXGI_FORMAT input_format;

    ComPtr<ID3D11Device> device;
    context->GetDevice(&device);
    if (!shader && FAILED(device->CreateComputeShader(stretch_shader, sizeof stretch_shader, nullptr, &shader))) return false;

    D3D11_TEXTURE2D_DESC from, to;
    small_picture->GetDesc(&from);
    screen->GetDesc(&to);
    const Size from_size = part.width ? part : Size{ from.Width, from.Height }, to_size = { to.Width, to.Height };
    // Copies only work between formats of the same kind
    const auto f = from.Format;
    const DXGI_FORMAT format = f == DXGI_FORMAT_B8G8R8X8_UNORM || f == DXGI_FORMAT_B8G8R8X8_TYPELESS || f == DXGI_FORMAT_B8G8R8X8_UNORM_SRGB ? DXGI_FORMAT_B8G8R8X8_UNORM :
                               f == DXGI_FORMAT_B8G8R8A8_UNORM || f == DXGI_FORMAT_B8G8R8A8_TYPELESS || f == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB ? DXGI_FORMAT_B8G8R8A8_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
    D3D11_TEXTURE2D_DESC d = { from_size.width, from_size.height, 1, 1, format, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE };
    if (!input || input_size != from_size || input_format != format)
    {
        input_size = {};
        if (FAILED(device->CreateTexture2D(&d, nullptr, input.ReleaseAndGetAddressOf())) ||
            FAILED(device->CreateShaderResourceView(input.Get(), nullptr, input_view.ReleaseAndGetAddressOf()))) return false;
        input_size = from_size;
        input_format = format;
    }
    if (!output || output_size != to_size)
    {
        output_size = {};
        d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        d.Width = to.Width; d.Height = to.Height; d.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
        if (FAILED(device->CreateTexture2D(&d, nullptr, output.ReleaseAndGetAddressOf())) ||
            FAILED(device->CreateUnorderedAccessView(output.Get(), nullptr, output_view.ReleaseAndGetAddressOf()))) return false;
        output_size = to_size;
    }

    const D3D11_BOX box = { 0, 0, 0, from_size.width, from_size.height, 1 };
    context->CopySubresourceRegion(input.Get(), 0, 0, 0, 0, small_picture, 0, &box);
    clear_compute_textures(context);
    context->CSSetShader(shader.Get(), nullptr, 0);
    context->CSSetShaderResources(0, 1, input_view.GetAddressOf());
    context->CSSetUnorderedAccessViews(0, 1, output_view.GetAddressOf(), nullptr);
    context->Dispatch((to.Width + 7) / 8, (to.Height + 7) / 8, 1);
    clear_compute_textures(context);
    context->CopyResource(screen, output.Get());
    return true;
}

bool low_resolution_stretch(ID3D11DeviceContext* context, ID3D11Texture2D* small_picture, ID3D11Texture2D* screen, Size part)
{
    ComPtr<ID3D11DeviceContext1> context1;
    if (FAILED(context->QueryInterface(IID_PPV_ARGS(&context1)))) return false;
    const SavedState saved(context1.Get());
    return low_resolution_resize(context, small_picture, screen, part);
}
