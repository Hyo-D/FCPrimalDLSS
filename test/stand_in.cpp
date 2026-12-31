// Stands in for the game, using its real shaders from a capture for the passes the mod looks for.
// Draws a detailed pattern with the game's two-position jitter and compares the final picture with
// a perfect one (256 samples per pixel). FCPrimal.exe <shader folder> <pixels moved per frame>
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dinput.h>
#include <wrl/client.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <algorithm>
#include <atomic>
using Microsoft::WRL::ComPtr;
#define CHECK(x) do { HRESULT r = (x); if (FAILED(r)) { printf("FAILED line %d %08lx\n", __LINE__, r); return 1; } } while (0)
constexpr UINT W = 1280, H = 720;

static const char* source = R"(
cbuffer View : register(b0) { row_major float4x4 invP, invV, P, V, VP, VRP, VRPprev; float4 rest[25]; float2 offsets; float2 r2; float4 r3[10]; };
cbuffer Inv : register(b1) { row_major float4x4 invVRP, invVRP2; };
cbuffer Scene : register(b2) { float2 pan; float samples; float irregular; };
float4 vs(uint i : SV_VertexID) : SV_Position { return float4((i << 1 & 2) * 2.0 - 1, 1 - (i & 2) * 2.0, 0.5, 1); }
float noise(float2 p)
{
    int2 c = floor(p); float2 f = p - c, w = f * f * (3 - 2 * f); float v[4];
    for (int i = 0; i < 4; ++i) { uint h = (uint)(c.x + (i & 1)) * 374761393u + (uint)(c.y + (i >> 1)) * 668265263u; h = (h ^ (h >> 13)) * 1274126177u; v[i] = ((h ^ (h >> 16)) & 1023) / 1023.0; }
    return lerp(lerp(v[0], v[1], w.x), lerp(v[2], v[3], w.x), w.y);
}
float3 pattern(float2 p)
{
    p += pan;
    if (irregular) return float3(noise(p / 5), noise(p / 11 + 90), noise(p / 29 + 50)) * 0.7 + 0.3 * (noise(p / 17 + 7) > 0.6);
    float a = frac(dot(p, float2(0.31, 0.083))) < 0.35, b = frac(dot(p, float2(-0.05, 0.21))) < 0.2;
    float2 c = fmod(p + 6400, 64) - 32; float ring = abs(length(c) - 20) < 0.7;
    return lerp(lerp(float3(0.1, 0.25, 0.1), float3(0.8, 0.6, 0.3), a * 0.6), float3(0.9, 0.95, 1), saturate(b * 0.5 + ring));
}
struct O { float4 c : SV_Target0; float4 e : SV_Target1; };
O scene(float4 p : SV_Position)
{
    O o; 
    if (samples > 1) { const float size_ratio = 256 / samples; float3 s = 0; for (int y = 0; y < 16; ++y) for (int x = 0; x < 16; ++x) s += pattern((floor(p.xy) + (float2(x, y) + 0.5) / 16) * size_ratio); o.c = float4(s / 256, 1); o.e = 0; return o; }
    float2 size = float2(1280, 720);
    float2 jitter = float2(-P[0][2], P[1][2]) * size / 2;     // what the camera matrix says
    o.c = float4(pattern(p.xy - jitter), 1);
    // All matrices must agree: screen -> direction -> screen
    float4 clip = float4(p.x / size.x * 2 - 1, 1 - p.y / size.y * 2, 0.01, 1);
    float4 q = mul(VRP, mul(invVRP, clip)); q /= q.w;
    float4 q2 = mul(P, mul(invP, clip)); q2 /= q2.w;
    float4 q3 = mul(VP, mul(invVRP2, clip)); q3 /= q3.w;
    o.e = float4(length((q.xy - clip.xy) * size / 2), length((q2.xy - clip.xy) * size / 2), length((q3.xy - clip.xy) * size / 2), length(offsets - jitter));
    return o;
}
)";

static ComPtr<ID3DBlob> compile(const char* entry, const char* target)
{
    ComPtr<ID3DBlob> code, error;
    if (FAILED(D3DCompile(source, strlen(source), nullptr, nullptr, nullptr, entry, target, 0, 0, &code, &error))) printf("%s\n", (char*)error->GetBufferPointer());
    return code;
}
static std::vector<char> load(const std::string& path)
{
    std::vector<char> data;
    FILE* f = nullptr;
    if (fopen_s(&f, path.c_str(), "rb") || !f) { printf("missing %s\n", path.c_str()); return data; }
    fseek(f, 0, SEEK_END); data.resize(ftell(f)); rewind(f); fread(data.data(), 1, data.size(), f); fclose(f);
    return data;
}

using M4 = double[4][4];
static void mul(const M4 a, const M4 b, M4 r) { for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) { r[i][j] = 0; for (int k = 0; k < 4; ++k) r[i][j] += a[i][k] * b[k][j]; } }
static void put(float* to, const M4 m) { for (int i = 0; i < 16; ++i) to[i] = (float)m[i / 4][i % 4]; }

static double now_ms()
{
    LARGE_INTEGER t, f; QueryPerformanceCounter(&t); QueryPerformanceFrequency(&f);
    return t.QuadPart * 1000.0 / f.QuadPart;
}
static void work(double ms) { const double end = now_ms() + ms; while (now_ms() < end) YieldProcessor(); }

// STAND_IN_THREADS="<ms>,<ms>": like many games, one thread reads the mouse and simulates while another draws the
// frame before. Measures how old the mouse movement is when its frame is handed over.
struct Simulation
{
    IDirectInputDevice8A* mouse; double ms; HANDLE full, empty; double slot; std::atomic<bool> stop;
};
static DWORD WINAPI simulate(void* p)
{
    Simulation& s = *(Simulation*)p;
    while (!s.stop)
    {
        DIMOUSESTATE state;
        s.mouse->GetDeviceState(sizeof state, &state);
        const double read = now_ms();
        static int n = 0;
        work(s.ms * (getenv("STAND_IN_UNEVEN") ? 0.7 + 0.6 * ((++n * 6007) % 97) / 96.0 : 1));
        WaitForSingleObject(s.empty, 2000);
        s.slot = read;
        ReleaseSemaphore(s.full, 1, nullptr);
    }
    return 0;
}

int main(int argc, char** argv)
{
    if (argc < 3) return 2;
    const std::string folder = argv[1];
    const float speed = (float)atof(argv[2]);
    ComPtr<IDirectInput8A> input;
    CHECK(DirectInput8Create(GetModuleHandleA(nullptr), DIRECTINPUT_VERSION, IID_IDirectInput8A, (void**)input.GetAddressOf(), nullptr));
    Sleep(1500);

    // STAND_IN_SCREEN=<w>x<h>: the screen is larger than the 3D picture
    UINT screen_w = W, screen_h = H;
    if (getenv("STAND_IN_SCREEN")) sscanf(getenv("STAND_IN_SCREEN"), "%ux%u", &screen_w, &screen_h);
    HWND window = CreateWindowExA(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, "STATIC", "stand-in", WS_POPUP, 0, 0, screen_w, screen_h, nullptr, nullptr, nullptr, nullptr);
    if (getenv("STAND_IN_VISIBLE"))  // frame generation only works in the window that has the focus
    {
        SetWindowLongPtrA(window, GWL_EXSTYLE, WS_EX_TOPMOST | WS_EX_TOOLWINDOW);
        SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        const DWORD other = GetWindowThreadProcessId(GetForegroundWindow(), nullptr);
        AttachThreadInput(GetCurrentThreadId(), other, TRUE);
        SetForegroundWindow(window); SetFocus(window);
        AttachThreadInput(GetCurrentThreadId(), other, FALSE);
        printf("focus %d | ", GetForegroundWindow() == window);
    }
    DXGI_SWAP_CHAIN_DESC s = {};
    s.BufferDesc = { screen_w, screen_h, {}, DXGI_FORMAT_R8G8B8A8_UNORM };
    s.SampleDesc.Count = 1; s.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; s.BufferCount = 1; s.OutputWindow = window; s.Windowed = TRUE;
    ComPtr<ID3D11Device> device; ComPtr<ID3D11DeviceContext> x; ComPtr<IDXGISwapChain> chain;
    CHECK(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &s, &chain, &device, nullptr, &x));
    ComPtr<ID3D11Texture2D> back; ComPtr<ID3D11RenderTargetView> back_view;
    CHECK(chain->GetBuffer(0, IID_PPV_ARGS(&back)));
    CHECK(device->CreateRenderTargetView(back.Get(), nullptr, &back_view));

    ComPtr<ID3D11VertexShader> vs, game_vs; ComPtr<ID3D11PixelShader> scene, blend, temporal, copy; ComPtr<ID3D11ComputeShader> motion_cs;
    auto code = compile("vs", "vs_5_0"); CHECK(device->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &vs));
    code = compile("scene", "ps_5_0"); CHECK(device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &scene));
    // The game's pixel shaders expect a texture coordinate as well
    const char* uv_source = "struct V{float4 p:SV_Position;float2 t:TEXCOORD;};V main(uint i:SV_VertexID){V v;v.t=float2(i<<1&2,i&2);v.p=float4(v.t*float2(2,-2)+float2(-1,1),0.5,1);return v;}";
    ComPtr<ID3DBlob> uv; CHECK(D3DCompile(uv_source, strlen(uv_source), nullptr, nullptr, nullptr, "main", "vs_5_0", 0, 0, &uv, nullptr));
    CHECK(device->CreateVertexShader(uv->GetBufferPointer(), uv->GetBufferSize(), nullptr, &game_vs));
    auto d1 = load(folder + "/db05509c5bd802bb.dxbc"), d2 = load(folder + "/9764a57ce13c7b29.dxbc"), d3 = load(folder + "/11f126508a2c1aa9.dxbc"), d4 = load(folder + "/1cf7127acb5c263f.dxbc");
    CHECK(device->CreatePixelShader(d4.data(), d4.size(), nullptr, &copy));
    CHECK(device->CreateComputeShader(d1.data(), d1.size(), nullptr, &motion_cs));
    CHECK(device->CreatePixelShader(d2.data(), d2.size(), nullptr, &blend));
    CHECK(device->CreatePixelShader(d3.data(), d3.size(), nullptr, &temporal));

    struct T { ComPtr<ID3D11Texture2D> t; ComPtr<ID3D11RenderTargetView> r; ComPtr<ID3D11ShaderResourceView> s; ComPtr<ID3D11UnorderedAccessView> u; };
    UINT make_w = W, make_h = H;
    const auto make = [&](DXGI_FORMAT resource, DXGI_FORMAT view, T& t) -> HRESULT {
        D3D11_TEXTURE2D_DESC d = { make_w, make_h, 1, 1, resource, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS };
        HRESULT r = device->CreateTexture2D(&d, nullptr, &t.t); if (FAILED(r)) return r;
        const CD3D11_RENDER_TARGET_VIEW_DESC rd(D3D11_RTV_DIMENSION_TEXTURE2D, view); const CD3D11_SHADER_RESOURCE_VIEW_DESC sd(D3D11_SRV_DIMENSION_TEXTURE2D, view, 0, 1);
        const CD3D11_UNORDERED_ACCESS_VIEW_DESC ud(D3D11_UAV_DIMENSION_TEXTURE2D, view);
        if (FAILED(r = device->CreateRenderTargetView(t.t.Get(), &rd, &t.r))) return r;
        if (FAILED(r = device->CreateShaderResourceView(t.t.Get(), &sd, &t.s))) return r;
        return device->CreateUnorderedAccessView(t.t.Get(), &ud, &t.u);
    };
    const auto RGBA = DXGI_FORMAT_R8G8B8A8_TYPELESS; const auto RGBAv = DXGI_FORMAT_R8G8B8A8_UNORM;
    T color, blended, history[2], accumulation, reference, depth, object_motion, motion, old_motion, errors;
    CHECK(make(RGBA, RGBAv, color)); CHECK(make(RGBA, RGBAv, blended)); CHECK(make(RGBA, RGBAv, history[0])); CHECK(make(RGBA, RGBAv, history[1]));
    CHECK(make(RGBA, RGBAv, accumulation)); CHECK(make(RGBA, RGBAv, reference)); CHECK(make(DXGI_FORMAT_R32_TYPELESS, DXGI_FORMAT_R32_FLOAT, depth));
    CHECK(make(DXGI_FORMAT_R16G16_TYPELESS, DXGI_FORMAT_R16G16_FLOAT, object_motion)); CHECK(make(DXGI_FORMAT_R16G16_TYPELESS, DXGI_FORMAT_R16G16_FLOAT, motion));
    CHECK(make(DXGI_FORMAT_R16G16_TYPELESS, DXGI_FORMAT_R16G16_FLOAT, old_motion)); CHECK(make(DXGI_FORMAT_R32G32B32A32_FLOAT, DXGI_FORMAT_R32G32B32A32_FLOAT, errors));

    const auto buffer = [&](UINT size, ComPtr<ID3D11Buffer>& b) { const D3D11_BUFFER_DESC d = { size, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE }; return device->CreateBuffer(&d, nullptr, &b); };
    const auto fill = [&](ID3D11Buffer* b, const void* data, size_t size) { D3D11_MAPPED_SUBRESOURCE m; if (SUCCEEDED(x->Map(b, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) { memcpy(m.pData, data, size); x->Unmap(b, 0); } };
    ComPtr<ID3D11Buffer> view, inverse, own, provider;
    CHECK(buffer(1024, view)); CHECK(buffer(256, inverse)); CHECK(buffer(64, own)); CHECK(buffer(128, provider));
    D3D11_SAMPLER_DESC sd = CD3D11_SAMPLER_DESC(CD3D11_DEFAULT()); ComPtr<ID3D11SamplerState> linear, point;
    CHECK(device->CreateSamplerState(&sd, &linear)); sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT; CHECK(device->CreateSamplerState(&sd, &point));

    // Which samplers does the mod change? Two material kinds yes, clamped and comparing ones no.
    ComPtr<ID3D11SamplerState> kinds[4];
    for (int i = 0; i < 4; ++i)
    {
        D3D11_SAMPLER_DESC k = CD3D11_SAMPLER_DESC(CD3D11_DEFAULT());
        k.Filter = i == 0 ? D3D11_FILTER_ANISOTROPIC : i == 3 ? D3D11_FILTER_COMPARISON_ANISOTROPIC : D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        k.MaxAnisotropy = 8; k.ComparisonFunc = i == 3 ? D3D11_COMPARISON_LESS : D3D11_COMPARISON_NEVER;
        k.AddressU = k.AddressV = i == 2 ? D3D11_TEXTURE_ADDRESS_CLAMP : D3D11_TEXTURE_ADDRESS_WRAP;
        CHECK(device->CreateSamplerState(&k, &kinds[i]));
    }

    const D3D11_VIEWPORT viewport = { 0, 0, W, H, 0, 1 };
    x->RSSetViewports(1, &viewport);
    x->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    const float black[4] = {}, far_away[4] = { 0.01f }, white[4] = { 1, 1, 1, 1 };
    x->ClearRenderTargetView(object_motion.r.Get(), black); x->ClearRenderTargetView(depth.r.Get(), far_away); x->ClearRenderTargetView(errors.r.Get(), white);
    ID3D11ShaderResourceView* no_srvs[8] = {}; ID3D11UnorderedAccessView* no_uav = nullptr;

    // The menu hides mouse and keys from the game; these calls must still work then
    ComPtr<IDirectInputDevice8A> mouse, keyboard;
    CHECK(input->CreateDevice(GUID_SysMouse, &mouse, nullptr)); CHECK(mouse->SetDataFormat(&c_dfDIMouse)); mouse->SetCooperativeLevel(window, DISCL_BACKGROUND | DISCL_NONEXCLUSIVE); mouse->Acquire();
    CHECK(input->CreateDevice(GUID_SysKeyboard, &keyboard, nullptr)); CHECK(keyboard->SetDataFormat(&c_dfDIKeyboard)); keyboard->SetCooperativeLevel(window, DISCL_BACKGROUND | DISCL_NONEXCLUSIVE); keyboard->Acquire();

    const int FRAMES = getenv("STAND_IN_FRAMES") ? atoi(getenv("STAND_IN_FRAMES")) : 90;  // must be even
    const DWORD wait = getenv("STAND_IN_WAIT") ? atoi(getenv("STAND_IN_WAIT")) : 0;
    ComPtr<ID3D11Texture2D> last_screen;
    ULONGLONG since = 0;
    double simulation_ms = 0, drawing_ms = 0;
    if (getenv("STAND_IN_THREADS")) sscanf(getenv("STAND_IN_THREADS"), "%lf,%lf", &simulation_ms, &drawing_ms);
    static Simulation simulation;
    std::vector<double> ages;
    if (simulation_ms)
    {
        simulation.mouse = mouse.Get(); simulation.ms = simulation_ms;
        simulation.full = CreateSemaphoreA(nullptr, 0, 1, nullptr); simulation.empty = CreateSemaphoreA(nullptr, 1, 1, nullptr);
        CreateThread(nullptr, 0, simulate, &simulation, 0, nullptr);
    }
    // STAND_IN_PAUSE=1..4: the last frames show a still picture instead of the 3D scene, in different ways
    const int pause = getenv("STAND_IN_PAUSE") ? atoi(getenv("STAND_IN_PAUSE")) : 0, PAUSE_FROM = pause ? FRAMES : 1 << 30, ALL = FRAMES + (pause ? 21 : 0);
    ComPtr<ID3D11ShaderResourceView> photo_view;
    T still, large_still; ComPtr<ID3D11PixelShader> darker;
    CHECK(make(RGBA, RGBAv, still)); make_w = screen_w; make_h = screen_h; CHECK(make(RGBA, RGBAv, large_still)); make_w = W; make_h = H;
    const char* darker_source = "Texture2D t:register(t0);SamplerState s:register(s0);float4 main(float4 p:SV_Position,float2 u:TEXCOORD):SV_Target{return float4(t.Sample(s,u).rgb*0.5,1);}";
    ComPtr<ID3DBlob> dark; CHECK(D3DCompile(darker_source, strlen(darker_source), nullptr, nullptr, nullptr, "main", "ps_5_0", 0, 0, &dark, nullptr));
    CHECK(device->CreatePixelShader(dark->GetBufferPointer(), dark->GetBufferSize(), nullptr, &darker));
    for (int frame = 0; frame < ALL; ++frame)
    {
        if (frame >= PAUSE_FROM)
        {
            if (frame == PAUSE_FROM)
            {
                x->CopyResource(still.t.Get(), history[(FRAMES - 1) % 2].t.Get());
                x->ClearRenderTargetView(large_still.r.Get(), black);
                x->CopySubresourceRegion(large_still.t.Get(), 0, 0, 0, 0, still.t.Get(), 0, nullptr);
            }
            if (pause >= 5 && frame == PAUSE_FROM)
            {
                ID3D11Texture2D* taken = pause == 5 || pause == 8 || pause == 9 ? still.t.Get() : last_screen.Get();
                D3D11_TEXTURE2D_DESC d; taken->GetDesc(&d); const UINT w = d.Width, h = d.Height; d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                ComPtr<ID3D11Texture2D> c; CHECK(device->CreateTexture2D(&d, nullptr, &c)); x->CopyResource(c.Get(), taken);
                std::vector<BYTE> photo(screen_w * screen_h * 4); D3D11_MAPPED_SUBRESOURCE m; CHECK(x->Map(c.Get(), 0, D3D11_MAP_READ, 0, &m));
                if (pause == 9) for (size_t k = 0; k < photo.size(); ++k) photo[k] = (BYTE)(k * 2654435761u >> 24);  // rubbish around it
                const UINT pw = pause == 7 ? w : W, ph = pause == 7 ? h : H;
                for (UINT py = 0; py < ph; ++py) for (UINT px = 0; px < pw; ++px) for (int k = 0; k < 3; ++k) photo[(py * screen_w + px) * 4 + k] = ((BYTE*)m.pData)[py * m.RowPitch + px * 4 + 2 - k] / (pause == 8 ? 2 : 1);
                x->Unmap(c.Get(), 0);
                D3D11_TEXTURE2D_DESC pd = { screen_w, screen_h, 1, 1, DXGI_FORMAT_B8G8R8X8_TYPELESS, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE }; const D3D11_SUBRESOURCE_DATA data = { photo.data(), screen_w * 4 };
                ComPtr<ID3D11Texture2D> p; CHECK(device->CreateTexture2D(&pd, &data, &p));
                const CD3D11_SHADER_RESOURCE_VIEW_DESC pv(D3D11_SRV_DIMENSION_TEXTURE2D, DXGI_FORMAT_B8G8R8X8_UNORM, 0, 1); CHECK(device->CreateShaderResourceView(p.Get(), &pv, &photo_view));
            }
            const float grey[4] = { 0.2f, 0.2f, 0.2f, 1 };
            x->ClearRenderTargetView(back_view.Get(), grey);
            x->OMSetRenderTargets(1, back_view.GetAddressOf(), nullptr);
            x->VSSetShader(game_vs.Get(), nullptr, 0); x->PSSetSamplers(0, 1, point.GetAddressOf());
            // 1 the usual copy, 2 another shader, 3 a large texture with the picture in its corner, 4 as 2 but the source is not known
            const D3D11_VIEWPORT whole = { 0, 0, (float)screen_w, (float)screen_h, 0, 1 };
            x->PSSetShader(pause == 1 || pause == 3 || pause >= 5 ? copy.Get() : darker.Get(), nullptr, 0);
            if (pause == 3 || pause >= 5) x->RSSetViewports(1, &whole);
            ID3D11ShaderResourceView* from[2] = { pause >= 5 ? photo_view.Get() : pause == 3 ? large_still.s.Get() : pause == 4 ? reference.s.Get() : still.s.Get() };
            if (pause == 4 && frame == PAUSE_FROM) { x->ClearRenderTargetView(reference.r.Get(), white); }
            x->PSSetShaderResources(0, 1, from);
            x->Draw(3, 0);
            { ComPtr<ID3D11ShaderResourceView> now; x->PSGetShaderResources(0, 1, &now); if (now.Get() != from[0]) { printf("STATE CHANGED in the pause\n"); return 1; } }
            x->RSSetViewports(1, &viewport);
            x->PSSetShaderResources(0, 1, no_srvs); x->OMSetRenderTargets(0, nullptr, nullptr);
            if (frame == ALL - 1) { D3D11_TEXTURE2D_DESC bd; back->GetDesc(&bd); last_screen.Reset(); CHECK(device->CreateTexture2D(&bd, nullptr, &last_screen)); x->CopyResource(last_screen.Get(), back.Get()); }
            CHECK(chain->Present(0, 0));
            continue;
        }
        double mouse_read = 0;
        if (simulation_ms)
        {
            if (getenv("STAND_IN_BUSY_WAIT")) while (WaitForSingleObject(simulation.full, 0) != WAIT_OBJECT_0) YieldProcessor();
            else WaitForSingleObject(simulation.full, 2000);
            mouse_read = simulation.slot;
            ReleaseSemaphore(simulation.empty, 1, nullptr);
            x->OMSetRenderTargets(0, nullptr, nullptr);
            const double spread = getenv("STAND_IN_UNEVEN") ? 0.7 + 0.6 * ((frame * 7919) % 101) / 100.0 : 1;
            work(drawing_ms * spread);
        }
        // The game's camera: jitter of +-0.25 pixels in every matrix
        const double jx = frame % 2 ? 0.25 : -0.25, jy = -jx, sx = 0.7, sy = 1.2448;
        const double a = 0.6, b = 0.2;
        M4 P = { { sx, 0, -2 * jx / W, 0 }, { 0, sy, 2 * jy / H, 0 }, { 0, 0, 1e-5, 0.1 }, { 0, 0, -1, 0 } };
        M4 iP = { { 1 / sx, 0, 0, -2 * jx / W / sx }, { 0, 1 / sy, 0, 2 * jy / H / sy }, { 0, 0, 0, -1 }, { 0, 0, 10, 1e-4 } };
        M4 yaw = { { cos(a), 0, sin(a), 0 }, { 0, 1, 0, 0 }, { -sin(a), 0, cos(a), 0 }, { 0, 0, 0, 1 } }, pitch = { { 1, 0, 0, 0 }, { 0, cos(b), -sin(b), 0 }, { 0, sin(b), cos(b), 0 }, { 0, 0, 0, 1 } };
        M4 V, iV, VRP, iVRP; mul(pitch, yaw, V); for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) iV[i][j] = V[j][i];
        mul(P, V, VRP); mul(iV, iP, iVRP);
        float v[256] = {}; put(v, iP); put(v + 16, iV); put(v + 32, P); put(v + 48, V); put(v + 64, VRP); put(v + 80, VRP);
        v[160] = W; v[161] = H; v[162] = 1.f / W; v[163] = 1.f / H; v[212] = (float)jx; v[213] = (float)jy;
        { M4 P0; memcpy(P0, P, sizeof P); P0[0][2] = P0[1][2] = 0; M4 before; mul(P0, V, before); put(v + 96, before);
          // The pattern moves as if the camera flew past a wall at the distance that the depth texture says
          const double distance = 0.1 / (0.01 + 1e-5), tx = 2.0 * speed / W * distance / sx, ty = -2.0 * speed * 0.5 / H * distance / sy;
          for (int i = 0; i < 3; ++i) { const double step = iV[i][0] * tx + iV[i][1] * ty; v[168 + i] = (float)(step * frame); v[172 + i] = (float)(step * (frame - 1)); } }
        fill(view.Get(), v, sizeof v);
        float iv[64] = {}; put(iv, iVRP); put(iv + 16, iVRP); fill(inverse.Get(), iv, sizeof iv);
        const float own_numbers[4] = { speed * frame, speed * frame * 0.5f, frame == FRAMES - 1 ? 0.f : 1.f, getenv("STAND_IN_IRREGULAR") ? 1.f : 0.f }; fill(own.Get(), own_numbers, 16);

        ID3D11SamplerState* set[4] = { kinds[0].Get(), kinds[1].Get(), kinds[2].Get(), kinds[3].Get() }, *got[4] = {};
        x->PSSetSamplers(4, 4, set);
        x->PSGetSamplers(4, 4, got);
        if (frame == 80 || frame == 0) { printf("frame %d mip bias:", frame); for (auto* g : got) { D3D11_SAMPLER_DESC k; g->GetDesc(&k); printf(" %.2f", k.MipLODBias); } printf(" | "); }
        for (auto* g : got) g->Release();

        x->PSSetShaderResources(0, 8, no_srvs);
        ID3D11RenderTargetView* two[] = { color.r.Get(), errors.r.Get() };
        x->OMSetRenderTargets(2, two, nullptr);
        x->VSSetShader(vs.Get(), nullptr, 0); x->PSSetShader(scene.Get(), nullptr, 0);
        ID3D11Buffer* cbs[] = { view.Get(), inverse.Get(), own.Get() }; x->PSSetConstantBuffers(0, 3, cbs);
        x->Draw(3, 0);

        // Camera motion: the pattern moves left by speed, so the previous position is further right
        float t[32] = {}; t[0] = t[5] = t[10] = t[15] = 1; t[3] = 2 * speed / W; t[7] = -2 * speed * 0.5f / H;
        t[20] = W; t[21] = H; t[22] = 1.f / W; t[23] = 1.f / H; t[24] = -0.075f; t[25] = 0.2f; t[26] = 10; t[27] = 96;
        fill(provider.Get(), t, sizeof t);
        x->OMSetRenderTargets(0, nullptr, nullptr);
        x->CSSetShader(motion_cs.Get(), nullptr, 0);
        ID3D11ShaderResourceView* in[] = { depth.s.Get(), object_motion.s.Get() }; x->CSSetShaderResources(0, 2, in);
        x->CSSetUnorderedAccessViews(0, 1, motion.u.GetAddressOf(), nullptr); x->CSSetConstantBuffers(0, 1, provider.GetAddressOf());
        x->Dispatch(W / 8, H / 8, 1);
        x->CSSetUnorderedAccessViews(0, 1, &no_uav, nullptr); x->CSSetShaderResources(0, 2, no_srvs);

        // SMAA is replaced by a copy; the draw is only there so that the mod sees the pass
        x->OMSetRenderTargets(1, blended.r.GetAddressOf(), nullptr);
        x->VSSetShader(game_vs.Get(), nullptr, 0); x->PSSetShader(blend.Get(), nullptr, 0);
        x->PSSetShaderResources(0, 1, color.s.GetAddressOf()); x->Draw(3, 0);
        x->OMSetRenderTargets(0, nullptr, nullptr);
        x->CopyResource(blended.t.Get(), color.t.Get());

        T &now = history[frame % 2], &before = history[1 - frame % 2];
        x->PSSetShaderResources(0, 8, no_srvs);
        x->OMSetRenderTargets(1, now.r.GetAddressOf(), nullptr);
        x->PSSetShader(temporal.Get(), nullptr, 0);
        ID3D11ShaderResourceView* ts[] = { motion.s.Get(), old_motion.s.Get(), blended.s.Get(), accumulation.s.Get(), before.s.Get() }; x->PSSetShaderResources(0, 5, ts);
        ID3D11SamplerState* samplers[] = { point.Get(), linear.Get() }; x->PSSetSamplers(0, 2, samplers); x->PSSetConstantBuffers(0, 1, provider.GetAddressOf());
        x->Draw(3, 0);
        // The mod must leave the state as it was
        ComPtr<ID3D11RenderTargetView> rt; ComPtr<ID3D11PixelShader> ps; ComPtr<ID3D11ShaderResourceView> t4; ComPtr<ID3D11ComputeShader> cs; D3D11_VIEWPORT vp; UINT one = 1;
        x->OMGetRenderTargets(1, &rt, nullptr); x->PSGetShader(&ps, nullptr, nullptr); x->PSGetShaderResources(4, 1, &t4); x->CSGetShader(&cs, nullptr, nullptr); x->RSGetViewports(&one, &vp);
        if (rt != now.r || ps != temporal || t4 != before.s || cs != motion_cs || vp.Width != W) { printf("STATE CHANGED in frame %d\n", frame); return 1; }

        x->OMSetRenderTargets(0, nullptr, nullptr); x->PSSetShaderResources(0, 8, no_srvs);
        x->CopyResource(accumulation.t.Get(), blended.t.Get()); x->CopyResource(old_motion.t.Get(), motion.t.Get());
        // The game's copy to the screen, which leaves a smaller picture in the corner
        x->OMSetRenderTargets(1, back_view.GetAddressOf(), nullptr);
        x->PSSetShader(copy.Get(), nullptr, 0); x->PSSetShaderResources(0, 1, now.s.GetAddressOf()); x->PSSetSamplers(0, 1, point.GetAddressOf());
        x->Draw(3, 0);
        x->PSSetShaderResources(0, 1, no_srvs); x->PSSetShader(temporal.Get(), nullptr, 0);
        if (frame == FRAMES / 2) since = GetTickCount64();
        if (wait) Sleep(wait);
        x->OMSetRenderTargets(1, blended.r.GetAddressOf(), nullptr);
        if (simulation_ms && frame > FRAMES / 2) ages.push_back(now_ms() - mouse_read);
        if (frame == FRAMES - 1) { D3D11_TEXTURE2D_DESC bd; back->GetDesc(&bd); CHECK(device->CreateTexture2D(&bd, nullptr, &last_screen)); x->CopyResource(last_screen.Get(), back.Get()); }  // Windows may swap it
        CHECK(chain->Present(0, 0));
        ComPtr<ID3D11RenderTargetView> rt2; ComPtr<ID3D11PixelShader> ps2; ComPtr<ID3D11VertexShader> vs2;
        x->OMGetRenderTargets(1, &rt2, nullptr); x->PSGetShader(&ps2, nullptr, nullptr); x->VSGetShader(&vs2, nullptr, nullptr);
        if (rt2 != blended.r || ps2 != temporal || vs2 != game_vs) { printf("STATE CHANGED by the menu in frame %d\n", frame); return 1; }
        x->OMSetRenderTargets(0, nullptr, nullptr);
        DIMOUSESTATE ms; BYTE keys[256];
        if (!simulation_ms) CHECK(mouse->GetDeviceState(sizeof ms, &ms));
        CHECK(keyboard->GetDeviceState(sizeof keys, keys));
        MSG message; while (PeekMessageA(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageA(&message);
    }

    const ULONGLONG since_end = GetTickCount64();
    const auto read = [&](ID3D11Texture2D* t, UINT pixel) {
        D3D11_TEXTURE2D_DESC d; t->GetDesc(&d); d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; d.MiscFlags = 0;
        ComPtr<ID3D11Texture2D> c; std::vector<BYTE> out(d.Width * d.Height * pixel); D3D11_MAPPED_SUBRESOURCE m;
        if (FAILED(device->CreateTexture2D(&d, nullptr, &c))) return out;
        x->CopyResource(c.Get(), t);
        if (SUCCEEDED(x->Map(c.Get(), 0, D3D11_MAP_READ, 0, &m))) { for (UINT y = 0; y < d.Height; ++y) memcpy(&out[y * d.Width * pixel], (BYTE*)m.pData + y * m.RowPitch, d.Width * pixel); x->Unmap(c.Get(), 0); }
        return out;
    };
    const float ref_numbers[4] = { speed * (FRAMES - 1), speed * (FRAMES - 1) * 0.5f, 256, getenv("STAND_IN_IRREGULAR") ? 1.f : 0.f }; fill(own.Get(), ref_numbers, 16);
    const auto errors_data = read(errors.t.Get(), 16);
    ID3D11Buffer* cbs[] = { view.Get(), inverse.Get(), own.Get() }; x->PSSetConstantBuffers(0, 3, cbs);
    ID3D11RenderTargetView* two[] = { reference.r.Get(), errors.r.Get() };
    x->OMSetRenderTargets(2, two, nullptr); x->VSSetShader(vs.Get(), nullptr, 0); x->PSSetShader(scene.Get(), nullptr, 0); x->Draw(3, 0);
    x->OMSetRenderTargets(0, nullptr, nullptr);

    const auto result = read(history[(FRAMES - 1) % 2].t.Get(), 4), perfect = read(reference.t.Get(), 4), raw = read(color.t.Get(), 4), screen = read(last_screen.Get(), 4);
    // The same perfect picture in the size of the screen
    T large; UINT small_w = W; const D3D11_VIEWPORT whole = { 0, 0, (float)screen_w, (float)screen_h, 0, 1 };
    make_w = screen_w; make_h = screen_h; CHECK(make(RGBA, RGBAv, large));
    const float large_numbers[4] = { ref_numbers[0], ref_numbers[1], 256.f * screen_w / small_w, ref_numbers[3] }; fill(own.Get(), large_numbers, 16);
    x->RSSetViewports(1, &whole); x->OMSetRenderTargets(1, large.r.GetAddressOf(), nullptr); x->Draw(3, 0); x->OMSetRenderTargets(0, nullptr, nullptr);
    const auto large_perfect = read(large.t.Get(), 4);
    double screen_error = 0; size_t values = 0;
    for (UINT y = 40; y < screen_h - 40; ++y) for (UINT i = 40; i < screen_w - 40; ++i) for (int c = 0; c < 3; ++c, ++values) { const size_t at = (y * screen_w + i) * 4 + c; const double e = (screen[at] - large_perfect[at]) / 255.0; screen_error += e * e; }
    printf("error on the screen %.4f | ", sqrt(screen_error / values));
    simulation.stop = true;
    if (!ages.empty())
    {
        std::sort(ages.begin(), ages.end());
        printf("mouse age when shown: median %.1f ms, 95%% %.1f ms | ", ages[ages.size() / 2], ages[ages.size() * 95 / 100]);
    }
    if (wait || simulation_ms) printf("real fps %.0f | ", 1000.0 * (FRAMES - FRAMES / 2) / (since_end - since));
    const auto rms = [&](const std::vector<BYTE>& a) { double sum = 0; int n = 0; for (UINT y = 40; y < H - 40; ++y) for (UINT i = 40; i < W - 40; ++i) for (int c = 0; c < 3; ++c) { const double e = (a[(y * W + i) * 4 + c] - perfect[(y * W + i) * 4 + c]) / 255.0; sum += e * e; ++n; } return sqrt(sum / n); };
    const auto menu = read(back.Get(), 4);  // drawn by the mod while showing
    for (const auto& [name, data] : { std::pair{ "result.bin", &result }, std::pair{ "menu.bin", &menu }, std::pair{ "perfect.bin", &perfect }, std::pair{ "screen.bin", &screen } })
        if (FILE* f = nullptr; !fopen_s(&f, name, "wb") && f) { fwrite(data->data(), 1, data->size(), f); fclose(f); }
    double worst[4] = {};
    for (size_t i = 0; i < errors_data.size() / 4; ++i) worst[i % 4] = fmax(worst[i % 4], fabs(((const float*)errors_data.data())[i]));
    printf("error: no AA %.4f, result %.4f | matrices disagree by at most %.4f %.4f %.4f px, motion offset %.4f px\n", rms(raw), rms(result), worst[0], worst[1], worst[2], worst[3]);
    return 0;
}
