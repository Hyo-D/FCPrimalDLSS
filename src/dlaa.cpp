// Runs DLAA in place of the last pass of the game's SMAA, which blends the picture with older ones.
// Inputs: the finished picture before SMAA and without interface, motion (previous minus current
// position, 1 = whole screen), and depth (1 near, 0 far).
#include "common.h"
#include "context_state.h"
#include "gpu_timer.h"
#include "low_resolution.h"
#include <cmath>
#include <cstdlib>
#include "nvsdk_ngx_helpers.h"
#include "sharpen_shader.h"  // made from sharpen.hlsl by build.bat

namespace
{
    const char* const PROJECT = "3f1f6f0a-94a1-4c5b-8b0e-6d2f7c1e52aa";  // a random number

    struct State
    {
        ComPtr<ID3D11Device> device;
        ComPtr<ID3D11DeviceContext1> context;
        ComPtr<ID3D11Texture2D> color, depth, motion, enlarged, sharpened;
        ComPtr<ID3D11ShaderResourceView> output_view;
        ComPtr<ID3D11UnorderedAccessView> sharpened_view;
        ComPtr<ID3D11ComputeShader> sharpen_shader;
        ComPtr<ID3D11Buffer> constants;
        ComPtr<ID3D11Resource> game_color;
        UINT width = 0, height = 0;  // of the game's 3D picture
        Size output, screen;
        bool filled = false;  // the screen has its large picture in this frame
        ComPtr<ID3D11Texture2D> replaced;  // the game's own result, which we replaced in this frame
        NVSDK_NGX_Parameter* parameters = nullptr;
        NVSDK_NGX_Handle* feature = nullptr;
        int asked_model = 0;  // what the feature was made for
        char model = 0;
        bool started = false, failed = false, restart = true, ran = false, has_depth = false;
        float jitter_sign_x = 1, jitter_sign_y = 1, motion_sign = 1;
        int good_frames = 0;
        const char* failure = "";
        FinishedFrame frame, last_frame;
        GpuTimer timer;
        UINT picture_width = 0, picture_height = 0;
    };
    State& s = *new State;  // never destroyed: DirectX may already be gone when the game closes

    // If the game dies while DLSS starts, this file stays behind and the next start leaves DLAA off.
    std::wstring marker() { return output_folder() + L"\\starting"; }

    void NVSDK_CONV ignore_log(const char*, NVSDK_NGX_Logging_Level, NVSDK_NGX_Feature) {}

    bool fail(const char* what, unsigned code = 0)
    {
        log_line("DLAA is off: %s (%08x)", what, code);
        s.failed = true;
        s.failure = what;
        DeleteFileW(marker().c_str());  // a clean end, not a crash
        return false;
    }

    bool start(ID3D11DeviceContext* context)
    {
        if (s.started) return true;
        if (GetFileAttributesW(marker().c_str()) != INVALID_FILE_ATTRIBUTES) return fail("the game closed while DLSS was starting last time; start it again to retry");
        const HANDLE file = CreateFileW(marker().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        if (file != INVALID_HANDLE_VALUE) CloseHandle(file);

        context->GetDevice(&s.device);
        if (FAILED(context->QueryInterface(IID_PPV_ARGS(&s.context)))) return fail("no Direct3D 11.1");
        char sign[8] = {};
        if (test_value("PRIMAL_DLAA_JITTER_X", sign, 8)) s.jitter_sign_x = (float)atof(sign);  // all only for the test
        if (test_value("PRIMAL_DLAA_JITTER_Y", sign, 8)) s.jitter_sign_y = (float)atof(sign);
        if (test_value("PRIMAL_DLAA_MOTION_SIGN", sign, 8)) s.motion_sign = (float)atof(sign);

        const std::wstring game_folder = output_folder() + L"\\..";  // where nvngx_dlss.dll is
        const wchar_t* folders[] = { game_folder.c_str() };
        NVSDK_NGX_FeatureCommonInfo info = {};
        info.PathListInfo.Path = folders;
        info.PathListInfo.Length = 1;
        info.LoggingInfo.LoggingCallback = ignore_log;
        info.LoggingInfo.DisableOtherLoggingSinks = true;
        NVSDK_NGX_Result r = NVSDK_NGX_D3D11_Init_with_ProjectID(PROJECT, NVSDK_NGX_ENGINE_TYPE_CUSTOM, "1.0", output_folder().c_str(), s.device.Get(), &info);
        if (NVSDK_NGX_FAILED(r)) return fail("NVIDIA's library did not start", r);
        r = NVSDK_NGX_D3D11_GetCapabilityParameters(&s.parameters);
        if (NVSDK_NGX_FAILED(r)) return fail("NVIDIA's library does not answer", r);
        int available = 0;
        s.parameters->Get(NVSDK_NGX_Parameter_SuperSampling_Available, &available);
        if (!available) return fail("DLSS is not available: is nvngx_dlss.dll next to FCPrimal.exe?");
        const D3D11_BUFFER_DESC b = { 16, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER };
        if (FAILED(s.device->CreateBuffer(&b, nullptr, &s.constants)) || FAILED(s.device->CreateComputeShader(sharpen_shader, sizeof sharpen_shader, nullptr, &s.sharpen_shader)))
            return fail("the sharpening shader could not be created");
        s.started = true;
        return true;
    }

    bool create_texture(DXGI_FORMAT format, ComPtr<ID3D11Texture2D>& texture, Size size)
    {
        const D3D11_TEXTURE2D_DESC d = { size.width, size.height, 1, 1, format, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS };
        return SUCCEEDED(s.device->CreateTexture2D(&d, nullptr, texture.ReleaseAndGetAddressOf()));
    }

    // The game draws smaller than the screen because the mod asked for it.
    bool is_asked_size(UINT width, UINT height) { const Size asked = low_resolution_asked(); return asked.width && asked == Size{ width, height } && asked.width < s.screen.width && asked.height < s.screen.height; }

    bool create_textures(UINT width, UINT height)
    {
        const Size input = { width, height }, output = is_asked_size(width, height) ? s.screen : input;
        if (s.color && s.width == width && s.height == height && s.output == output) return true;
        s.output = output;
        s.frame = {};
        textures_bias_changed();
        s.width = width;
        s.height = height;
        s.has_depth = false;
        if (s.feature) NVSDK_NGX_D3D11_ReleaseFeature(s.feature);
        s.feature = nullptr;
        return create_texture(DXGI_FORMAT_R8G8B8A8_UNORM, s.color, input) && create_texture(DXGI_FORMAT_R8G8B8A8_UNORM, s.enlarged, output) &&
               create_texture(DXGI_FORMAT_R16G16_FLOAT, s.motion, input) && create_texture(DXGI_FORMAT_R32_FLOAT, s.depth, input) &&
               create_texture(DXGI_FORMAT_R8G8B8A8_UNORM, s.sharpened, output) &&
               SUCCEEDED(s.device->CreateShaderResourceView(s.enlarged.Get(), nullptr, s.output_view.ReleaseAndGetAddressOf())) &&
               SUCCEEDED(s.device->CreateUnorderedAccessView(s.sharpened.Get(), nullptr, s.sharpened_view.ReleaseAndGetAddressOf()));
    }

    ID3D11Texture2D* sharpen()
    {
        if (settings().sharpness == 0) return s.enlarged.Get();
        const float numbers[4] = { settings().sharpness / 10.f };
        clear_compute_textures(s.context.Get());
        s.context->UpdateSubresource(s.constants.Get(), 0, nullptr, numbers, 0, 0);
        s.context->CSSetShader(s.sharpen_shader.Get(), nullptr, 0);
        s.context->CSSetConstantBuffers(0, 1, s.constants.GetAddressOf());
        s.context->CSSetShaderResources(0, 1, s.output_view.GetAddressOf());
        s.context->CSSetUnorderedAccessViews(0, 1, s.sharpened_view.GetAddressOf(), nullptr);
        s.context->Dispatch((s.output.width + 7) / 8, (s.output.height + 7) / 8, 1);
        clear_compute_textures(s.context.Get());
        return s.sharpened.Get();
    }

    bool create_feature()
    {
        NVSDK_NGX_DLSS_Create_Params p = {};
        const float scale = (float)s.output.width / s.width;
        const bool half = scale > 1.85f;
        const auto quality = scale == 1 ? NVSDK_NGX_PerfQuality_Value_DLAA : scale < 1.6f ? NVSDK_NGX_PerfQuality_Value_MaxQuality :
                             half ? NVSDK_NGX_PerfQuality_Value_MaxPerf : NVSDK_NGX_PerfQuality_Value_Balanced;
        p.Feature = { s.width, s.height, s.output.width, s.output.height, quality };
        p.InFeatureCreateFlags = NVSDK_NGX_DLSS_Feature_Flags_MVLowRes | NVSDK_NGX_DLSS_Feature_Flags_DepthInverted;
        // Automatic is NVIDIA's own choice: M for half the size, K for the others
        s.asked_model = settings().model;
        s.model = s.asked_model ? DLSS_MODELS[s.asked_model] : half ? 'M' : 'K';
        for (const char* name : { NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_DLAA, NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Quality,
                                  NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Balanced, NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Performance })
            s.parameters->Set(name, (unsigned)(s.model - 'A' + 1));  // NVIDIA counts them from A = 1
        char ignored[4];
        const bool pretend_failure = s.asked_model && test_value("PRIMAL_DLAA_MODEL_FAILS", ignored, 4);
        const NVSDK_NGX_Result r = pretend_failure ? NVSDK_NGX_Result_Fail : NGX_D3D11_CREATE_DLSS_EXT(s.context.Get(), &s.feature, s.parameters, &p);
        if (NVSDK_NGX_FAILED(r) && s.asked_model)
        {
            log_line("model %c could not be created (%08x), going back to the automatic choice", s.model, (unsigned)r);
            s.feature = nullptr;
            settings().model = 0;
            settings_save();
            return create_feature();
        }
        if (NVSDK_NGX_FAILED(r)) return fail("DLAA could not be created", r);
        log_line("%s created, %ux%u to %ux%u, model %c", scale == 1 ? "DLAA" : "DLSS", s.width, s.height, s.output.width, s.output.height, s.model);
        s.restart = true;
        return true;
    }

    ComPtr<ID3D11Texture2D> texture_of(ID3D11View* view, D3D11_TEXTURE2D_DESC& d)
    {
        ComPtr<ID3D11Resource> resource;
        ComPtr<ID3D11Texture2D> texture;
        d = {};
        if (view) view->GetResource(&resource);
        if (resource && SUCCEEDED(resource.As(&texture))) texture->GetDesc(&d);
        return texture;
    }

    bool fits(const D3D11_TEXTURE2D_DESC& d, DXGI_FORMAT first, DXGI_FORMAT last)
    {
        return d.Width == s.width && d.Height == s.height && d.Format >= first && d.Format <= last && d.SampleDesc.Count == 1 && d.MipLevels == 1 && d.ArraySize == 1;
    }
    bool is_color(const D3D11_TEXTURE2D_DESC& d) { return fits(d, DXGI_FORMAT_R8G8B8A8_TYPELESS, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB); }

    bool unsuitable(const char* what, const D3D11_TEXTURE2D_DESC& d)
    {
        static int logged = 0;
        if (logged++ < 5) log_line("unexpected %s: %ux%u format %d, using the game's SMAA in this frame", what, d.Width, d.Height, d.Format);
        return false;
    }
}

char dlaa_model() { return s.model; }
bool dlaa_healthy() { return !s.failed; }
const char* dlaa_failure() { return s.failure; }
void dlaa_measure(bool on) { s.timer.switch_on(on); }
float dlaa_gpu_ms() { return s.timer.milliseconds(); }
void dlaa_picture_size(UINT& width, UINT& height) { width = s.picture_width; height = s.picture_height; }

// Written to the log whenever it changes, to find out if the game can draw at a lower resolution.
static void note_size(int kind, const char* name, const D3D11_TEXTURE2D_DESC& d)
{
    static UINT known[3][2];
    static int logged = 0;
    if (known[kind][0] == d.Width && known[kind][1] == d.Height) return;
    known[kind][0] = d.Width;
    known[kind][1] = d.Height;
    if (logged++ < 60) log_line("size of %s: %ux%u", name, d.Width, d.Height);
}
void dlaa_restart_history() { s.restart = true; }

void dlaa_remember_depth(ID3D11DeviceContext* context)
{
    ComPtr<ID3D11ShaderResourceView> view;
    context->CSGetShaderResources(0, 1, &view);
    D3D11_TEXTURE2D_DESC d;
    const auto depth = texture_of(view.Get(), d);
    note_size(0, "depth", d);
    s.picture_width = d.Width;
    s.picture_height = d.Height;
    if (s.failed || !s.depth) return;
    if (!depth || !fits(d, DXGI_FORMAT_R32_TYPELESS, DXGI_FORMAT_R32_FLOAT)) { unsuitable("depth", d); return; }
    mod_is_drawing = true;
    context->CopyResource(s.depth.Get(), depth.Get());
    mod_is_drawing = false;
    s.has_depth = true;
}

void dlaa_remember_color(ID3D11DeviceContext* context)
{
    ComPtr<ID3D11ShaderResourceView> view;
    context->PSGetShaderResources(0, 1, &view);
    s.game_color.Reset();
    D3D11_TEXTURE2D_DESC d;
    if (const auto picture = texture_of(view.Get(), d)) { s.game_color = picture; note_size(1, "picture before SMAA", d); }
}

bool dlaa_replace_temporal_pass(ID3D11DeviceContext* context)
{
    if (s.failed) return false;
    ComPtr<ID3D11RenderTargetView> target_view;
    ID3D11ShaderResourceView* views[3] = {};
    context->OMGetRenderTargets(1, &target_view, nullptr);
    context->PSGetShaderResources(0, 3, views);
    D3D11_TEXTURE2D_DESC target_d, motion_d, color_d;
    const auto target = texture_of(target_view.Get(), target_d);
    const auto motion = texture_of(views[0], motion_d);
    auto color = texture_of(views[2], color_d);  // after SMAA, used if the original is unknown
    for (auto* view : views) if (view) view->Release();
    if (!target) return false;
    note_size(2, "picture after SMAA", target_d);

    const bool was_ready = s.color && s.width == target_d.Width && s.height == target_d.Height;
    if (!start(context)) return false;
    if (!create_textures(target_d.Width, target_d.Height)) return fail("no memory for textures");
    if (!was_ready) return false;  // depth is only copied from the next frame on

    ComPtr<ID3D11Texture2D> original;
    if (s.game_color && SUCCEEDED(s.game_color.As(&original)))
    {
        D3D11_TEXTURE2D_DESC d;
        original->GetDesc(&d);
        if (is_color(d)) { color = original; color_d = d; }
    }
    s.game_color.Reset();
    if (!is_color(target_d)) return unsuitable("target", target_d);
    if (!color || !is_color(color_d)) return unsuitable("picture", color_d);
    if (!motion || !fits(motion_d, DXGI_FORMAT_R16G16_TYPELESS, DXGI_FORMAT_R16G16_FLOAT)) return unsuitable("motion", motion_d);
    if (!s.has_depth) return false;
    s.has_depth = false;

    if (s.feature && s.asked_model != settings().model)  // the player has chosen another one
    {
        NVSDK_NGX_D3D11_ReleaseFeature(s.feature);
        s.feature = nullptr;
    }

    // Creating DLSS may touch anything, running it only the compute shader.
    const SavedState saved(s.context.Get(), s.feature ? SaveWhat::ComputeAndTargets : SaveWhat::Everything);
    if (!s.feature && !create_feature()) return false;

    s.timer.start(s.context.Get());
    s.context->CopyResource(s.color.Get(), color.Get());
    s.context->CopyResource(s.motion.Get(), motion.Get());

    const Jitter jitter = camera_jitter();
    NVSDK_NGX_D3D11_DLSS_Eval_Params p = {};
    p.Feature.pInColor = s.color.Get();
    p.Feature.pInOutput = s.enlarged.Get();
    p.pInDepth = s.depth.Get();
    p.pInMotionVectors = s.motion.Get();
    p.InJitterOffsetX = jitter.x * s.jitter_sign_x;
    p.InJitterOffsetY = jitter.y * s.jitter_sign_y;
    p.InRenderSubrectDimensions = { s.width, s.height };
    p.InMVScaleX = (float)s.width * s.motion_sign;
    p.InMVScaleY = (float)s.height * s.motion_sign;
    p.InReset = s.restart;
    const NVSDK_NGX_Result r = NGX_D3D11_EVALUATE_DLSS_EXT(s.context.Get(), s.feature, s.parameters, &p);
    if (NVSDK_NGX_SUCCEED(r))
    {
        ID3D11Texture2D* result = sharpen();
        if (s.output == Size{ s.width, s.height }) s.context->CopyResource(target.Get(), result);
        else
        {
            // Too large for the game's texture. It is put on the screen when the game copies this one there.
            // The pause menu shows it as well, so it gets a small version of our picture.
            if (!low_resolution_resize(s.context.Get(), result, target.Get())) s.context->CopyResource(target.Get(), s.color.Get());
            s.replaced = target;
        }
        s.frame = { s.depth.Get(), s.motion.Get(), result, { s.width, s.height }, s.output, jitter, s.restart };
    }
    s.timer.stop(s.context.Get());
    // Send the end mark now. Otherwise it waits for the game's next commands, and the time in which the
    // graphics card has nothing to do would be counted as well.
    if (s.timer.is_on()) s.context->Flush();
    if (NVSDK_NGX_FAILED(r)) return fail("DLAA stopped", r);

    s.restart = false;
    s.ran = true;
    if (++s.good_frames == 60) { DeleteFileW(marker().c_str()); log_line("DLAA is running"); }
    return true;
}

void dlaa_set_screen(Size screen) { s.screen = screen; }
Size dlaa_screen() { return s.screen; }
ID3D11Texture2D* dlaa_last_large_picture() { return s.frame.result; }
Size dlaa_render_size() { return { s.width, s.height }; }
bool dlaa_is_enlarging() { return is_asked_size(low_resolution_asked().width, low_resolution_asked().height); }
float dlaa_texture_bias() { return s.width && s.output.width > s.width ? std::log2((float)s.width / s.output.width) : 0; }

static bool plain(const D3D11_TEXTURE2D_DESC& d) { return d.Format >= DXGI_FORMAT_R8G8B8A8_TYPELESS && d.Format <= DXGI_FORMAT_R8G8B8A8_UNORM_SRGB && d.SampleDesc.Count == 1 && d.MipLevels == 1 && d.ArraySize == 1; }
static bool is_screen(const D3D11_TEXTURE2D_DESC& d) { return plain(d) && d.Width == s.screen.width && d.Height == s.screen.height; }
static bool is_small_picture(const D3D11_TEXTURE2D_DESC& d) { return plain(d) && is_asked_size(d.Width, d.Height); }

bool dlaa_screen_is_empty() { return !s.filled && dlaa_is_enlarging(); }

static bool note_way(int way, const char* text)
{
    static bool logged[3];
    if (!logged[way]) log_line("still picture: %s", text);
    return logged[way] = true;
}

static bool draws_into_corner(ID3D11DeviceContext* context)
{
    D3D11_VIEWPORT area[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
    UINT count = ARRAYSIZE(area);
    context->RSGetViewports(&count, area);
    const Size asked = low_resolution_asked();
    return count && area[0].TopLeftX == 0 && area[0].TopLeftY == 0 && area[0].Width == asked.width && area[0].Height == asked.height;
}

bool dlaa_replace_still_picture(ID3D11DeviceContext* context)
{
    ComPtr<ID3D11RenderTargetView> target_view;
    ComPtr<ID3D11ShaderResourceView> source_view;
    context->OMGetRenderTargets(1, &target_view, nullptr);
    D3D11_TEXTURE2D_DESC target_d, source_d;
    const auto target = texture_of(target_view.Get(), target_d);
    if (!target || !is_screen(target_d)) return false;
    context->PSGetShaderResources(0, 1, &source_view);
    const auto source = texture_of(source_view.Get(), source_d);
    // Pictures from files can't be drawn to, those that the game has drawn itself can.
    if (!source || !is_small_picture(source_d) || !(source_d.BindFlags & D3D11_BIND_RENDER_TARGET)) return false;
    if (draws_into_corner(context)) return false;  // enlarged afterwards, which keeps what the game's shader does to it
    if (!low_resolution_stretch(context, source.Get(), target.Get())) return false;
    note_way(0, "enlarged instead of the game's draw");
    return s.filled = true;
}

void dlaa_enlarge_corner(ID3D11DeviceContext* context)
{
    if (!draws_into_corner(context)) return;
    ComPtr<ID3D11RenderTargetView> target_view;
    context->OMGetRenderTargets(1, &target_view, nullptr);
    D3D11_TEXTURE2D_DESC d;
    const auto target = texture_of(target_view.Get(), d);
    if (!target || !is_screen(d) || !low_resolution_stretch(context, target.Get(), target.Get(), low_resolution_asked())) return;
    note_way(1, "enlarged after the game drew it in the corner");
    s.filled = true;
}

bool dlaa_replace_region_copy(ID3D11DeviceContext* context, ID3D11Resource* to, UINT x, UINT y, ID3D11Resource* from, const D3D11_BOX* box)
{
    if (x || y || (box && (box->left || box->top))) return false;
    ComPtr<ID3D11Texture2D> target, source;
    if (!to || !from || FAILED(to->QueryInterface(IID_PPV_ARGS(&target))) || FAILED(from->QueryInterface(IID_PPV_ARGS(&source)))) return false;
    D3D11_TEXTURE2D_DESC target_d, source_d;
    target->GetDesc(&target_d);
    source->GetDesc(&source_d);
    if (!is_screen(target_d) || target_d.Usage != D3D11_USAGE_DEFAULT || !is_small_picture(source_d)) return false;
    if (!low_resolution_stretch(context, source.Get(), target.Get())) return false;
    note_way(2, "enlarged instead of a copy into the corner");
    return true;
}

bool dlaa_replace_copy(ID3D11DeviceContext* context)
{
    ComPtr<ID3D11RenderTargetView> target_view;
    ComPtr<ID3D11ShaderResourceView> source_view;
    context->OMGetRenderTargets(1, &target_view, nullptr);
    context->PSGetShaderResources(0, 1, &source_view);
    D3D11_TEXTURE2D_DESC target_d, source_d;
    const auto target = texture_of(target_view.Get(), target_d), source = texture_of(source_view.Get(), source_d);
    if (!target || !source || !is_screen(target_d) || !is_small_picture(source_d)) return false;
    s.filled = true;

    static int logged = 0;
    const bool has_result = s.ran && source == s.replaced;
    if (logged < 2 && logged == (has_result ? 1 : 0)) { ++logged; log_line("the copy to the screen now takes %s", has_result ? "the picture of DLSS" : "a simply enlarged picture"); }
    if (!has_result) return low_resolution_stretch(context, source.Get(), target.Get());
    mod_is_drawing = true;
    context->CopyResource(target.Get(), s.frame.result);
    mod_is_drawing = false;
    return true;
}

bool dlaa_last_frame(FinishedFrame& frame) { frame = s.last_frame; return frame.result != nullptr; }

bool dlaa_end_frame()
{
    const bool ran = s.ran;
    s.ran = false;
    s.replaced.Reset();
    s.filled = false;
    s.game_color.Reset();
    s.last_frame = ran ? s.frame : FinishedFrame();
    return ran;
}
