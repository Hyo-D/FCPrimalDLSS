// DLAA for Far Cry Primal. Loaded as dinput8.dll, changes no game file.
//
// The function table that all swap chains share is never written: Steam's overlay hooks it too, and
// both would call each other (learned from FarCry4-DLSS). The game's swap chain gets its own copy.
#include "common.h"
#include "dx12_presenter.h"
#include "frame_generation.h"
#include "fullscreen.h"
#include "graphics_card.h"
#include "low_resolution.h"
#include "pacing.h"
#include <cstring>

void* replace_entry(void** table, int slot, void* replacement)
{
    DWORD old;
    if (!VirtualProtect(&table[slot], sizeof(void*), PAGE_READWRITE, &old)) return table[slot];
    void* before = InterlockedExchangePointer(&table[slot], replacement);
    VirtualProtect(&table[slot], sizeof(void*), old, &old);
    return before;
}

bool game_is_in_front()
{
    DWORD owner = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &owner);
    return owner == GetCurrentProcessId();
}

bool replace_pointer(void** location, void* replacement, void** original)
{
    if (original) *original = *location;
    return replace_entry(location, 0, replacement) != nullptr;
}

void test_save_shown_picture(IDXGISwapChain* swap_chain);  // test_pictures.cpp

static volatile LONG shown_pictures;
void count_shown_picture() { InterlockedIncrement(&shown_pictures); }
LONG take_shown_pictures() { return InterlockedExchange(&shown_pictures, 0); }

using Present1Function = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
static Present1Function original_present1;
static PresentFunction original_present;
static void* copied_table[1 + 128];
static void** const own_table = copied_table + 1;
static void** shared_table;
static SRWLOCK attach_lock = SRWLOCK_INIT;

static HRESULT STDMETHODCALLTYPE our_present(IDXGISwapChain* swap_chain, UINT interval, UINT flags)
{
    if (flags & DXGI_PRESENT_TEST) return original_present(swap_chain, interval, flags);  // only a question, shows nothing
    count_shown_picture();
    // Streamline shows one of our pictures, maybe on a thread of its own. It would allow tearing, we don't.
    if (dx12_is_own_swap_chain(swap_chain))
    {
        test_save_shown_picture(swap_chain);
        return original_present(swap_chain, interval, flags & ~DXGI_PRESENT_ALLOW_TEARING);
    }

    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    if (SUCCEEDED(swap_chain->GetDevice(IID_PPV_ARGS(&device)))) device->GetImmediateContext(&context);
    if (!context) return original_present(swap_chain, interval, flags);
    graphics_card_detect(swap_chain);
    low_resolution_frame();
    if (frame_generation_is_running()) pacing_before_present();
    hooks_frame_ended(swap_chain, context.Get());

    HRESULT result;
    if (dx12_present(swap_chain, context.Get(), interval, original_present, result)) InterlockedDecrement(&shown_pictures);  // counted above, when it was really shown
    else result = original_present(swap_chain, interval, flags);
    frame_generation_begin_frame();
    return result;
}

static HRESULT STDMETHODCALLTYPE our_present1(IDXGISwapChain* swap_chain, UINT interval, UINT flags, const DXGI_PRESENT_PARAMETERS* parameters)
{
    if (dx12_is_own_swap_chain(swap_chain) && !(flags & DXGI_PRESENT_TEST))
    {
        count_shown_picture();
        test_save_shown_picture(swap_chain);
        flags &= ~DXGI_PRESENT_ALLOW_TEARING;
    }
    return original_present1(swap_chain, interval, flags, parameters);
}

void present_attach(IDXGISwapChain* swap_chain)
{
    AcquireSRWLockExclusive(&attach_lock);
    void*** table = (void***)swap_chain;
    if (!shared_table)
    {
        memcpy(copied_table, *table - 1, sizeof copied_table);
        original_present = (PresentFunction)own_table[8];
        own_table[8] = (void*)&our_present;
        original_present1 = (Present1Function)own_table[22];
        own_table[22] = (void*)&our_present1;
        fullscreen_hook_install(own_table);
        shared_table = *table;
    }
    if (*table == shared_table) InterlockedExchangePointer((void**)table, own_table);
    ReleaseSRWLockExclusive(&attach_lock);
}

using CreateTargetView = HRESULT(STDMETHODCALLTYPE*)(ID3D11Device*, ID3D11Resource*, const D3D11_RENDER_TARGET_VIEW_DESC*, ID3D11RenderTargetView**);
static CreateTargetView original_target_view;

static HRESULT STDMETHODCALLTYPE our_target_view(ID3D11Device* device, ID3D11Resource* resource, const D3D11_RENDER_TARGET_VIEW_DESC* desc, ID3D11RenderTargetView** out)
{
    ComPtr<IDXGIResource> picture;
    ComPtr<IDXGISwapChain> swap_chain;
    if (resource) resource->QueryInterface(IID_PPV_ARGS(&picture));
    if (picture) picture->GetParent(IID_PPV_ARGS(&swap_chain));  // only works for back buffers
    if (swap_chain) present_attach(swap_chain.Get());
    return original_target_view(device, resource, desc, out);
}

static DWORD WINAPI start(void*)
{
    ComPtr<ID3D11Device> device;  // all D3D11 devices share one function table
    const HRESULT result = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, nullptr);
    if (FAILED(result)) { log_line("no D3D11 device: %08lx", result); return 0; }
    void** table = *(void***)device.Get();
    hooks_device(table);
    original_target_view = (CreateTargetView)table[9];
    replace_entry(table, 9, (void*)&our_target_view);
    log_line("device hooks ready");
    device.Detach();  // keep d3d11.dll and the table alive
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, void*)
{
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    DisableThreadLibraryCalls(self);
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    const wchar_t* program = wcsrchr(path, L'\\');
    if (!program || _wcsicmp(program + 1, L"FCPrimal.exe") != 0) return TRUE;

    GetModuleFileNameW(self, path, MAX_PATH);
    *wcsrchr(path, L'\\') = 0;
    log_open(std::wstring(path) + L"\\primal_dlaa");
    log_line("Primal DLAA test version 6.1, process %lu", GetCurrentProcessId());
    settings_load();
    low_resolution_prepare();  // must happen before the game reads its settings
    if (HANDLE thread = CreateThread(nullptr, 0, start, nullptr, 0, nullptr)) CloseHandle(thread);
    return TRUE;
}
