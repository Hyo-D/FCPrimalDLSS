// Recognises the passes of the game by their shaders, and catches the camera numbers on their way
// to the graphics card. Direct3D rewrites some entries of the context's table while running, so
// they are put back at calls that stay hooked.
#include "common.h"
#include "context_state.h"
#include "frame_generation.h"
#include "menu.h"
#include <atomic>
#include <cstring>
#include "low_resolution.h"
#include "still_picture.h"

namespace
{
    enum Role { NONE = -1, CAMERA_MOTION, SMAA_BLEND, TEMPORAL, COPY, ROLES };
    constexpr uint64_t HASHES[ROLES] = { 0xdb05509c5bd802bb, 0x9764a57ce13c7b29, 0x11f126508a2c1aa9, 0x1cf7127acb5c263f };
    std::atomic<void*> shaders[ROLES];

    enum Slot { PS_SHADER = 9, PS_SAMPLERS = 10, DRAW_INDEXED = 12, DRAW = 13, MAP = 14, UNMAP = 15, TARGETS = 33, DISPATCH = 41, COPY_REGION = 46, UPDATE = 48, CS_SHADER = 69, SLOTS = 72 };
    void* hooks[SLOTS];
    void* originals[SLOTS];
    void** table;
    ID3D11DeviceContext* game_context;

    bool active = false;
    bool ps_temporal = false, ps_blend = false, ps_copy = false, cs_motion = false;
    int maps, updates;

    using Ctx = ID3D11DeviceContext;
    template <class F> F original(int slot, F) { return (F)originals[slot]; }
    bool ours(Ctx* x) { return x == game_context && !mod_is_drawing; }

    void keep_hooks()
    {
        for (int i = 0; i < SLOTS; ++i)
        {
            if (!hooks[i] || table[i] == hooks[i]) continue;
            originals[i] = table[i];
            replace_entry(table, i, hooks[i]);
        }
    }

    // ---- Shaders ----

    const GUID HASH_NOTE = { 0x7d0c1f52, 0x3a4b, 0x4e0d, { 0x9a, 0x11, 0x52, 0x6c, 0x0e, 0x71, 0x24, 0x8b } };
    using CreateShader = HRESULT(STDMETHODCALLTYPE*)(ID3D11Device*, const void*, SIZE_T, ID3D11ClassLinkage*, ID3D11DeviceChild**);
    CreateShader original_ps, original_cs;

    template <CreateShader* function>
    HRESULT STDMETHODCALLTYPE create(ID3D11Device* device, const void* code, SIZE_T size, ID3D11ClassLinkage* linkage, ID3D11DeviceChild** out)
    {
        const HRESULT result = (*function)(device, code, size, linkage, out);
        if (FAILED(result) || !code || !out || !*out) return result;
        uint64_t hash = 14695981039346656037ull;  // FNV-1a
        for (SIZE_T i = 0; i < size; ++i) hash = (hash ^ ((const BYTE*)code)[i]) * 1099511628211ull;
        (*out)->SetPrivateData(HASH_NOTE, sizeof hash, &hash);
        for (int i = 0; i < ROLES; ++i)
        {
            void* now_other = *out;
            if (hash == HASHES[i]) { shaders[i] = *out; log_line("found shader %d of %d", i + 1, ROLES); }
            else shaders[i].compare_exchange_strong(now_other, nullptr);  // the address was used again
        }
        return result;
    }

    void STDMETHODCALLTYPE h_ps_shader(Ctx* x, ID3D11PixelShader* s, ID3D11ClassInstance* const* i, UINT n)
    {
        original(PS_SHADER, &h_ps_shader)(x, s, i, n);
        if (!ours(x)) return;
        ps_temporal = s && s == shaders[TEMPORAL];
        ps_blend = s && s == shaders[SMAA_BLEND];
        ps_copy = s && s == shaders[COPY] && dlaa_is_enlarging();
        if (ps_temporal || ps_blend || ps_copy) keep_hooks();
    }
    void STDMETHODCALLTYPE h_cs_shader(Ctx* x, ID3D11ComputeShader* s, ID3D11ClassInstance* const* i, UINT n)
    {
        original(CS_SHADER, &h_cs_shader)(x, s, i, n);
        if (!ours(x)) return;
        cs_motion = s && s == shaders[CAMERA_MOTION];
        if (cs_motion) keep_hooks();
    }

    void STDMETHODCALLTYPE h_samplers(Ctx* x, UINT first, UINT count, ID3D11SamplerState* const* samplers)
    {
        ID3D11SamplerState* replaced[D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT];
        if (active && samplers && count <= D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT && ours(x) && textures_replace(count, samplers, replaced)) samplers = replaced;
        original(PS_SAMPLERS, &h_samplers)(x, first, count, samplers);
    }

    // ---- Passes ----

    // Logs how the game fills the screen when there is no 3D picture, for example in the pause menu.
    int notes_left = 0, pauses_logged = 0;
    void note_draw(Ctx* x, UINT count)
    {
        if (notes_left <= 0) return;
        ComPtr<ID3D11RenderTargetView> target;
        ComPtr<ID3D11ShaderResourceView> sources[3];
        ComPtr<ID3D11PixelShader> shader;
        x->OMGetRenderTargets(1, &target, nullptr);
        x->PSGetShaderResources(0, 1, &sources[0]); x->PSGetShaderResources(1, 1, &sources[1]); x->PSGetShaderResources(2, 1, &sources[2]);
        x->PSGetShader(&shader, nullptr, nullptr);
        const auto describe = [](ID3D11View* view, char* text, size_t size) {
            ComPtr<ID3D11Resource> resource;
            ComPtr<ID3D11Texture2D> texture;
            D3D11_TEXTURE2D_DESC d = {};
            if (view) view->GetResource(&resource);
            if (resource && SUCCEEDED(resource.As(&texture))) texture->GetDesc(&d);
            sprintf_s(text, size, "%ux%u/%d/%x", d.Width, d.Height, d.Format, d.BindFlags);
            return d.Width;
        };
        char to[64], from[3][64];
        if (describe(target.Get(), to, sizeof to) < low_resolution_asked().width) return;
        for (int i = 0; i < 3; ++i) describe(sources[i].Get(), from[i], sizeof from[i]);
        D3D11_VIEWPORT area[16] = {};
        UINT areas = 16, size = sizeof(uint64_t);
        uint64_t hash = 0;
        x->RSGetViewports(&areas, area);
        if (shader) shader->GetPrivateData(HASH_NOTE, &size, &hash);
        --notes_left;
        log_line("  still: draw n=%u ps=%016llx to %s area %.0f,%.0f %.0fx%.0f from %s %s %s", count, hash, to, area[0].TopLeftX, area[0].TopLeftY, area[0].Width, area[0].Height, from[0], from[1], from[2]);
    }

    // True if the game's draw must be skipped.
    bool before_draw(Ctx* x, UINT count)
    {
        if (notes_left > 0 && ours(x)) note_draw(x, count);
        if (ps_copy && ours(x))
        {
            const bool done = dlaa_replace_copy(x);
            keep_hooks();
            if (done) return true;
        }
        if (count <= 6 && !ps_temporal && !ps_blend && ours(x) && dlaa_screen_is_empty() && dlaa_replace_still_picture(x)) { keep_hooks(); return true; }
        if (count <= 6 && !ps_temporal && !ps_blend && ours(x) && dlaa_screen_is_empty()) still_picture_before_draw(x);
        if (!(ps_temporal || ps_blend) || !settings().dlaa || !ours(x)) return false;
        if (ps_blend) { dlaa_remember_color(x); return false; }
        const bool done = dlaa_replace_temporal_pass(x);
        keep_hooks();
        return done;
    }
    void after_draw(Ctx* x, UINT count)
    {
        if (count > 6 || !ours(x) || !dlaa_screen_is_empty()) return;
        still_picture_after_draw(x);
        dlaa_enlarge_corner(x);
        keep_hooks();
    }
    void STDMETHODCALLTYPE h_draw(Ctx* x, UINT n, UINT s) 
    {
        if (before_draw(x, n)) return;
        original(DRAW, &h_draw)(x, n, s);
        after_draw(x, n);
    }
    void STDMETHODCALLTYPE h_draw_indexed(Ctx* x, UINT n, UINT s, INT b) 
    {
        if (before_draw(x, n)) return;
        original(DRAW_INDEXED, &h_draw_indexed)(x, n, s, b);
        after_draw(x, n);
    }
    void STDMETHODCALLTYPE h_copy_region(Ctx* x, ID3D11Resource* to, UINT sub, UINT left, UINT top, UINT front, ID3D11Resource* from, UINT from_sub, const D3D11_BOX* box)
    {
        if (!sub && !from_sub && !front && ours(x) && dlaa_is_enlarging() && dlaa_replace_region_copy(x, to, left, top, from, box)) { keep_hooks(); return; }
        original(COPY_REGION, &h_copy_region)(x, to, sub, left, top, front, from, from_sub, box);
    }

    void STDMETHODCALLTYPE h_dispatch(Ctx* x, UINT a, UINT b, UINT c)
    {
        if (cs_motion && settings().dlaa && ours(x)) dlaa_remember_depth(x);
        original(DISPATCH, &h_dispatch)(x, a, b, c);
    }
    void STDMETHODCALLTYPE h_targets(Ctx* x, UINT n, ID3D11RenderTargetView* const* t, ID3D11DepthStencilView* d)
    {
        if (ours(x)) frame_generation_drawing_begins();
        original(TARGETS, &h_targets)(x, n, t, d);
        if (ours(x)) keep_hooks();
    }

    // ---- Camera numbers ----
    // Between Map and Unmap the game writes into our memory instead, because reading the real one is slow.

    struct Borrowed { ID3D11Resource* buffer = nullptr; void* real = nullptr; UINT size = 0; alignas(16) float numbers[256]; };
    Borrowed borrowed[16];

    UINT wanted_size(ID3D11Resource* resource)
    {
        D3D11_RESOURCE_DIMENSION kind;
        resource->GetType(&kind);
        if (kind != D3D11_RESOURCE_DIMENSION_BUFFER) return 0;
        D3D11_BUFFER_DESC d;
        ((ID3D11Buffer*)resource)->GetDesc(&d);
        return (d.BindFlags & D3D11_BIND_CONSTANT_BUFFER) && camera_wants(d.ByteWidth) ? d.ByteWidth : 0;
    }

    HRESULT STDMETHODCALLTYPE h_map(Ctx* x, ID3D11Resource* r, UINT sub, D3D11_MAP type, UINT flags, D3D11_MAPPED_SUBRESOURCE* m)
    {
        const HRESULT result = original(MAP, &h_map)(x, r, sub, type, flags, m);
        if (FAILED(result) || !m || type != D3D11_MAP_WRITE_DISCARD || !settings().dlaa || !ours(x)) return result;
        const UINT size = wanted_size(r);
        if (!size) return result;
        for (Borrowed& b : borrowed)
        {
            if (b.buffer) continue;
            b.buffer = r; b.real = m->pData; b.size = size;
            m->pData = b.numbers;
            ++maps;
            break;
        }
        return result;
    }
    void STDMETHODCALLTYPE h_unmap(Ctx* x, ID3D11Resource* r, UINT sub)
    {
        if (x == game_context)
            for (Borrowed& b : borrowed)
            {
                if (b.buffer != r) continue;
                camera_edit(b.numbers, b.size);
                memcpy(b.real, b.numbers, b.size);
                b.buffer = nullptr;
                break;
            }
        original(UNMAP, &h_unmap)(x, r, sub);
    }
    void STDMETHODCALLTYPE h_update(Ctx* x, ID3D11Resource* r, UINT sub, const D3D11_BOX* box, const void* data, UINT row, UINT depth)
    {
        if (settings().dlaa && r && data && !box && ours(x))
            if (const UINT size = wanted_size(r))
            {
                alignas(16) float numbers[256];
                memcpy(numbers, data, size);
                camera_edit(numbers, size);
                ++updates;
                original(UPDATE, &h_update)(x, r, sub, box, numbers, row, depth);
                return;
            }
        original(UPDATE, &h_update)(x, r, sub, box, data, row, depth);
    }

    void install(ID3D11DeviceContext* context)
    {
        hooks[PS_SHADER] = (void*)&h_ps_shader; hooks[CS_SHADER] = (void*)&h_cs_shader;
        hooks[PS_SAMPLERS] = (void*)&h_samplers;
        hooks[DRAW] = (void*)&h_draw; hooks[DRAW_INDEXED] = (void*)&h_draw_indexed;
        hooks[DISPATCH] = (void*)&h_dispatch; hooks[TARGETS] = (void*)&h_targets;
        hooks[COPY_REGION] = (void*)&h_copy_region; hooks[MAP] = (void*)&h_map; hooks[UNMAP] = (void*)&h_unmap; hooks[UPDATE] = (void*)&h_update;
        table = *(void***)context;
        game_context = context;
        char off[4];
        if (GetEnvironmentVariableA("PRIMAL_DLAA_OFF", off, 4)) settings().dlaa = false;  // for the test
        log_line("watching the game's context");
    }
}

void hooks_device(void** device_table)
{
    original_ps = (CreateShader)device_table[15]; replace_entry(device_table, 15, (void*)&create<&original_ps>);
    original_cs = (CreateShader)device_table[18]; replace_entry(device_table, 18, (void*)&create<&original_cs>);
}

bool dlaa_is_active() { return active; }

void hooks_frame_ended(IDXGISwapChain* swap_chain, ID3D11DeviceContext* context)
{
    if (!game_context) install(context);
    if (context != game_context) return;

    const bool ran = dlaa_end_frame();
    const bool was_active = active;
    active = ran && settings().dlaa && dlaa_healthy();
    if (active != was_active) log_line("DLAA %s", active ? "active" : "paused (menu, SMAA off, or switched off)");
    if (was_active && !active) dlaa_restart_history();

    // The first frame without 3D may still be in transition, the tenth one is typical
    static int without_3d = 1000;
    if (ran) still_picture_forget();
    without_3d = ran ? 0 : without_3d + 1;
    notes_left = (without_3d == 1 || without_3d == 10) && dlaa_is_enlarging() && pauses_logged++ < 8 ? 25 : 0;

    DXGI_SWAP_CHAIN_DESC d = {};
    swap_chain->GetDesc(&d);
    const Size screen = { d.BufferDesc.Width, d.BufferDesc.Height }, render_size = dlaa_render_size();
    dlaa_set_screen(screen);
    camera_begin_frame(render_size.width ? render_size : screen, screen, active);
    menu_frame(swap_chain, context);
    keep_hooks();

    static int frames = 0;
    if (++frames % 3000 == 0 || frames == 100)
    {
        log_line("frame %d, %ux%u, DLAA %s, camera buffers written with Map %d, UpdateSubresource %d", frames, d.BufferDesc.Width, d.BufferDesc.Height, active ? "active" : "not active", maps, updates);
        camera_log_and_reset_counts();
        maps = updates = 0;
    }
}
