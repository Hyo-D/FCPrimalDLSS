// Structure and mouse handling follow the menu of FarCry4-DLSS (MIT, see LICENSE-FarCry4-DLSS.txt).
#include "menu.h"
#include "context_state.h"
#include "frame_generation.h"
#include "graphics_card.h"
#include "input.h"
#include "low_resolution.h"
#include "imgui.h"
#include "imgui_impl_dx11.h"
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <functional>

namespace
{
    const ImVec4 RED(1, 0.45f, 0.35f, 1), GREEN(0.5f, 0.9f, 0.5f, 1), YELLOW(1, 0.8f, 0.35f, 1), GREY(0.7f, 0.7f, 0.7f, 1);
    enum Row { ROW_DLAA, ROW_QUALITY, ROW_SHARPNESS, ROW_TEXTURES, ROW_FRAMEGEN, ROW_DISPLAY, ROW_LANGUAGE, ROWS };
    int selected = ROW_DLAA;

    const char* tr(const char* english, const char* spanish) { return settings().spanish ? spanish : english; }

    char message[128];
    ULONGLONG message_until;

    // ---- Frame times ----

    struct
    {
        static const int CAPACITY = 1000;
        float ms[CAPACITY];
        int added;
        double last;
        float fps, low, shown_ms, on_screen;  // on_screen: with generated frames  // low: the average of the slowest 1 %. Loading pauses don't count.
        double updated;

        void add_now()
        {
            LARGE_INTEGER count, frequency;
            QueryPerformanceCounter(&count);
            QueryPerformanceFrequency(&frequency);
            const double now = count.QuadPart * 1000.0 / frequency.QuadPart;
            if (last > 0 && now - last < 1000) ms[added++ % CAPACITY] = (float)(now - last);
            last = now;
            if (now - updated < 500 || !added) return;
            on_screen = (float)(take_shown_pictures() * 1000.0 / (now - updated));
            updated = now;

            float sum = 0;
            int n = 0;
            const int known = std::min(added, CAPACITY);
            while (n < known && sum < 1000) sum += ms[(added - 1 - n++) % CAPACITY];
            shown_ms = sum / n;
            fps = 1000 / shown_ms;

            static float sorted[CAPACITY];
            std::copy(ms, ms + known, sorted);
            const int slowest = std::max(known / 100, 1);
            std::partial_sort(sorted, sorted + slowest, sorted + known, std::greater<float>());
            sum = 0;
            for (int i = 0; i < slowest; ++i) sum += sorted[i];
            low = 1000 * slowest / sum;
        }
    } frames;

    // ---- Changing settings ----

    void set_dlaa(bool on)
    {
        settings().dlaa = on;
        settings_save();
        dlaa_restart_history();
        log_line("DLAA %s", on ? "on" : "off, the game's SMAA is used");
    }

    void set_frame_generation(int added)
    {
        settings().frame_generation = std::clamp(added, 0, frame_generation_most());
        settings_save();
        log_line("frame generation set to %dx by the player", settings().frame_generation + 1);
    }

    void set_quality(int quality)
    {
        settings().quality = std::clamp(quality, 0, QUALITIES - 1);
        settings_save();
        log_line("quality %d chosen, used after a restart", settings().quality);
    }

    void set_language(bool spanish)
    {
        settings().spanish = spanish;
        settings_save();
    }

    void set_sharpness(int value)
    {
        settings().sharpness = std::clamp(value, 0, 10);
        settings_save();
        log_line("sharpness %d of 10", settings().sharpness);
    }

    void set_texture_bias(float value)
    {
        settings().texture_bias = std::clamp(value, -2.f, 0.f);
        textures_bias_changed();
        settings_save();
        log_line("texture bias %.2f", settings().texture_bias);
    }

    void change_selected(int step)
    {
        switch (selected)
        {
        case ROW_DLAA: set_dlaa(step > 0); break;
        case ROW_QUALITY: set_quality(settings().quality + step); break;
        case ROW_SHARPNESS: set_sharpness(settings().sharpness + step); break;
        case ROW_TEXTURES: set_texture_bias(settings().texture_bias - 0.25f * step); break;
        case ROW_FRAMEGEN: if (frame_generation_most()) set_frame_generation(std::min(settings().frame_generation, frame_generation_most()) + step); break;
        case ROW_LANGUAGE: set_language(step > 0); break;
        case ROW_DISPLAY: settings().show_fps = step > 0; settings_save(); break;
        }
    }

    // ---- Keyboard ----

    void open_or_close(bool open, HWND window)
    {
        message_until = 0;
        input_set_menu_open(open, window);
    }

    void handle_keys(HWND window)
    {
        if (input_key_pressed(settings().menu_key)) open_or_close(!input_menu_is_open(), window);
        if (input_key_pressed(VK_F8))
        {
            set_dlaa(!settings().dlaa);
            menu_show_message("%s", settings().dlaa ? dlaa_is_enlarging() ? "DLSS" : "DLAA" : tr("DLAA off (game's SMAA)", "DLAA desactivado (SMAA del juego)"));
        }
        const bool less = input_key_pressed(VK_F6), more = input_key_pressed(VK_F7);
        if (less || more)
        {
            set_sharpness(settings().sharpness + (more ? 1 : -1));
            menu_show_message("%s: %d", tr("Sharpness", "Nitidez"), settings().sharpness);
        }
        if (!input_menu_is_open()) return;
        if (input_key_pressed(VK_UP, true)) selected = (selected + ROWS - 1) % ROWS;
        if (input_key_pressed(VK_DOWN, true)) selected = (selected + 1) % ROWS;
        if (input_key_pressed(VK_LEFT, true)) change_selected(-1);
        if (input_key_pressed(VK_RIGHT, true)) change_selected(1);
    }

    // ---- Drawing ----

    void label(Row row, const char* text, float text_size)
    {
        ImGui::AlignTextToFramePadding();
        if (row == selected) ImGui::TextColored(ImGui::GetStyle().Colors[ImGuiCol_SliderGrabActive], "> %s", text);
        else ImGui::Text("   %s", text);
        ImGui::SameLine(text_size * 12);
        ImGui::SetNextItemWidth(-text_size / 2);
    }

    void draw_status()
    {
        ImGui::PushTextWrapPos();
        if (!dlaa_healthy())
            ImGui::TextColored(RED, "%s: %s", tr("DLAA could not run", "DLAA no pudo funcionar"), dlaa_failure());
        else if (!settings().dlaa)
            ImGui::TextColored(GREY, "%s", tr("Off: the game's own anti-aliasing is used.", "Desactivado: se usa el antialiasing del juego."));
        else if (dlaa_is_active())
        {
            ImGui::TextColored(GREEN, "%s", dlaa_is_enlarging() ? tr("DLSS is running", "DLSS funcionando") : tr("DLAA is running", "DLAA funcionando"));
            if (dlaa_gpu_ms() > 0) { ImGui::SameLine(); ImGui::TextColored(GREEN, "(%.2f ms GPU)", dlaa_gpu_ms()); }
        }
        else
            ImGui::TextColored(YELLOW, "%s", tr("Waiting for the 3D picture. If this stays, set the game's anti-aliasing to SMAA.",
                                                "Esperando la imagen 3D. Si no cambia, pon el antialiasing del juego en SMAA."));
        ImGui::PopTextWrapPos();
    }

    int monitor_hertz()
    {
        static int hertz = 0, calls = 0;
        if (calls++ % 200) return hertz;
        MONITORINFOEXW monitor = {};
        monitor.cbSize = sizeof monitor;
        DEVMODEW mode = {};
        mode.dmSize = sizeof mode;
        if (GetMonitorInfoW(MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY), &monitor) && EnumDisplaySettingsW(monitor.szDevice, ENUM_CURRENT_SETTINGS, &mode)) hertz = (int)mode.dmDisplayFrequency;
        return hertz;
    }

    void draw_frame_generation_status()
    {
        if (!frame_generation_most())
        {
            ImGui::PushTextWrapPos();
            ImGui::TextDisabled(tr("Frame generation needs an RTX 40 or newer (this is: %s)", "El frame generation necesita una RTX 40 o posterior (esta es: %s)"), graphics_card_name());
            ImGui::PopTextWrapPos();
            return;
        }
        if (!settings().frame_generation) return;
        const char* text = nullptr;
        ImVec4 color = RED;
        switch (frame_generation_status())
        {
        case FrameGenerationStatus::Ready:
            if (frame_generation_is_running()) { text = tr("Frame generation is running", "Frame generation funcionando"); color = GREEN; }
            else { text = tr("Frame generation needs DLAA and a 3D picture", "El frame generation necesita DLAA y una imagen 3D"); color = YELLOW; }
            break;
        case FrameGenerationStatus::Dx12Off: text = tr("Frame generation is starting", "Iniciando el frame generation"); color = YELLOW; break;
        case FrameGenerationStatus::Fullscreen: text = tr("Frame generation: set the game to borderless and restart it", "Frame generation: pon el juego en modo sin bordes y reinícialo"); break;
        case FrameGenerationStatus::FilesMissing: text = tr("Frame generation: NVIDIA's files are missing in primal_dlaa\\framegen", "Frame generation: faltan los archivos de NVIDIA en primal_dlaa\\framegen"); break;
        case FrameGenerationStatus::Unsupported: text = tr("Frame generation needs an RTX 40 or newer and hardware GPU scheduling", "El frame generation necesita una RTX 40 o posterior y la programación de GPU por hardware"); break;
        case FrameGenerationStatus::Failed: text = tr("Frame generation could not start, see dlaa.log", "El frame generation no pudo iniciarse, mira dlaa.log"); break;
        }
        ImGui::PushTextWrapPos();
        ImGui::TextColored(color, "%s", text);
        const int hertz = monitor_hertz();
        // NVIDIA keeps a little below the monitor's rate, for example 224 of 240, by slowing the game down.
        const float limit = hertz - hertz * hertz / 3600.f;
        if (frame_generation_is_running() && hertz > 1 && frames.on_screen > limit * 0.97f)
            ImGui::TextColored(YELLOW, tr("Limit of your monitor (%d Hz) reached: the game draws fewer real frames. A lower setting gives less delay.",
                                          "Límite de tu monitor (%d Hz) alcanzado: el juego dibuja menos frames reales. Un nivel menor da menos retraso."), hertz);
        ImGui::PopTextWrapPos();
    }

    void draw_menu(float text_size)
    {
        bool stays_open = true;
        ImGui::SetNextWindowPos(ImVec2(text_size * 2, text_size * 2), ImGuiCond_Once);
        ImGui::SetNextWindowSize(ImVec2(text_size * 27, 0));
        if (ImGui::Begin("Far Cry Primal DLAA / DLSS", &stays_open, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse))
        {
            label(ROW_DLAA, "DLAA / DLSS", text_size);
            bool on = settings().dlaa;
            if (ImGui::Checkbox("##dlaa", &on)) { selected = ROW_DLAA; set_dlaa(on); }

            label(ROW_QUALITY, tr("Quality", "Calidad"), text_size);
            const char* const names[QUALITIES] = { tr("DLAA (best picture)", "DLAA (mejor imagen)"), tr("DLSS Quality", "DLSS Calidad"), tr("DLSS Balanced", "DLSS Equilibrado"), tr("DLSS Performance", "DLSS Rendimiento") };
            int quality = settings().quality;
            if (ImGui::Combo("##quality", &quality, names, QUALITIES)) { selected = ROW_QUALITY; set_quality(quality); }

            // While a slider is dragged only the number changes; it is saved when the button is released
            label(ROW_SHARPNESS, tr("Sharpness", "Nitidez"), text_size);
            ImGui::SliderInt("##sharpness", &settings().sharpness, 0, 10, "%d", ImGuiSliderFlags_AlwaysClamp);
            if (ImGui::IsItemActive()) selected = ROW_SHARPNESS;
            if (ImGui::IsItemDeactivatedAfterEdit()) set_sharpness(settings().sharpness);

            label(ROW_TEXTURES, tr("Texture detail", "Detalle de texturas"), text_size);
            static int detail;
            static bool dragging = false;
            if (!dragging) detail = (int)(-settings().texture_bias * 4 + 0.5f);
            ImGui::SliderInt("##textures", &detail, 0, 8, "%d", ImGuiSliderFlags_AlwaysClamp);
            dragging = ImGui::IsItemActive();
            if (dragging) selected = ROW_TEXTURES;
            if (ImGui::IsItemDeactivatedAfterEdit()) set_texture_bias(detail * -0.25f);

            label(ROW_FRAMEGEN, "Frame generation", text_size);
            const char* const times[] = { frame_generation_most() ? tr("Off", "Desactivado") : tr("Not available", "No disponible"), "2x", "3x", "4x", "5x", "6x" };
            const int choices = std::min(frame_generation_most() + 1, 6);  // only what this graphics card can do
            ImGui::BeginDisabled(choices == 1);
            int added = std::min(settings().frame_generation, choices - 1);
            if (ImGui::Combo("##framegen", &added, times, choices)) { selected = ROW_FRAMEGEN; set_frame_generation(added); }
            ImGui::EndDisabled();

            label(ROW_DISPLAY, tr("Show FPS", "Mostrar FPS"), text_size);
            if (ImGui::Checkbox("##fps", &settings().show_fps)) { selected = ROW_DISPLAY; settings_save(); }

            label(ROW_LANGUAGE, tr("Language", "Idioma"), text_size);
            if (ImGui::RadioButton("English", !settings().spanish)) { selected = ROW_LANGUAGE; set_language(false); }
            ImGui::SameLine();
            if (ImGui::RadioButton("Español", settings().spanish)) { selected = ROW_LANGUAGE; set_language(true); }

            ImGui::Separator();
            draw_status();
            draw_frame_generation_status();
            const ImVec2 size_now = ImGui::GetIO().DisplaySize;
            if (low_resolution_for(settings().quality, { (UINT)size_now.x, (UINT)size_now.y }) != low_resolution_asked())
                ImGui::TextColored(YELLOW, "%s", tr("Restart the game to use the new quality", "Reinicia el juego para usar la nueva calidad"));
            UINT width, height;
            dlaa_picture_size(width, height);
            const ImVec2 screen = ImGui::GetIO().DisplaySize;
            if (width) ImGui::TextDisabled("%s: %ux%u    %s: %.0fx%.0f", tr("3D picture", "Imagen 3D"), width, height, tr("Screen", "Pantalla"), screen.x, screen.y);
            if (frame_generation_is_running()) ImGui::TextDisabled(tr("On the screen: %.0f FPS", "En pantalla: %.0f FPS"), frames.on_screen);
            ImGui::TextDisabled("%.0f FPS    1%% low: %.0f    %.1f ms", frames.fps, frames.low, frames.shown_ms);
            ImGui::TextDisabled("%s", tr("Insert: close    F8: compare    F6/F7: sharpness", "Insert: cerrar    F8: comparar    F6/F7: nitidez"));
        }
        ImGui::End();
        if (!stays_open) open_or_close(false, nullptr);
    }

    const ImGuiWindowFlags CORNER = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing;

    void draw_fps(float text_size, float width)
    {
        ImGui::SetNextWindowPos(ImVec2(width - text_size, text_size), 0, ImVec2(1, 0));
        ImGui::SetNextWindowBgAlpha(0.65f);
        ImGui::Begin("##display", nullptr, CORNER);
        if (frame_generation_is_running()) ImGui::Text(tr("%.0f FPS (%.0f real)", "%.0f FPS (%.0f reales)"), frames.on_screen, frames.fps);
        else ImGui::Text("%.0f FPS", frames.fps);
        ImGui::Text("1%% low %.0f   %.1f ms", frames.low, frames.shown_ms);
        if (dlaa_is_active() && dlaa_gpu_ms() > 0) ImGui::Text("%s %.2f ms", dlaa_is_enlarging() ? "DLSS" : "DLAA", dlaa_gpu_ms());
        ImGui::End();
    }

    void draw_message(float text_size)
    {
        ImGui::SetNextWindowPos(ImVec2(text_size * 2, text_size * 2));
        ImGui::Begin("##message", nullptr, CORNER);
        ImGui::TextUnformatted(message);
        ImGui::End();
    }

    // ---- Mouse ----

    // Only for the test: PRIMAL_DLAA_TEST_CLICK=x,y[,x,y] presses the mouse there for some frames
    bool simulated_mouse(float& x, float& y, bool& down)
    {
        static int state = -1, sx, sy, sx2 = -1, sy2, frame;
        if (state < 0)
        {
            char text[32];
            state = GetEnvironmentVariableA("PRIMAL_DLAA_TEST_CLICK", text, 32) && sscanf_s(text, "%d,%d,%d,%d", &sx, &sy, &sx2, &sy2) >= 2;
        }
        if (!state) return false;
        ++frame;
        x = (float)sx; y = (float)sy; down = frame > 5 && frame < 10;
        if (sx2 >= 0 && frame > 200) { x = (float)sx2; y = (float)sy2; down = frame > 205 && frame < 210; }  // a second click later
        return true;
    }

    void pass_mouse(HWND window, float width, float height)
    {
        static float x = width / 4, y = height / 4;
        const MouseMotion motion = input_take_mouse_motion();
        bool down = game_is_in_front() && (GetAsyncKeyState(VK_LBUTTON) & 0x8000);

        // In the game's menus the Windows cursor is visible. While playing it is hidden and held
        // in place, so we draw one and move it ourselves.
        CURSORINFO cursor = { sizeof cursor };
        const bool visible = GetCursorInfo(&cursor) && (cursor.flags & CURSOR_SHOWING);
        RECT area;
        if (simulated_mouse(x, y, down)) {}
        else if (visible && ScreenToClient(window, &cursor.ptScreenPos) && GetClientRect(window, &area) && area.right && area.bottom)
        {
            x = cursor.ptScreenPos.x * width / area.right;
            y = cursor.ptScreenPos.y * height / area.bottom;
        }
        else { x += motion.x; y += motion.y; }
        x = std::clamp(x, 0.f, width - 1);
        y = std::clamp(y, 0.f, height - 1);

        ImGuiIO& io = ImGui::GetIO();
        io.MouseDrawCursor = input_menu_is_open() && !visible;
        io.AddMousePosEvent(x, y);
        io.AddMouseButtonEvent(0, down);
        if (motion.wheel) io.AddMouseWheelEvent(0, motion.wheel / 120.f);
    }

    // ---- Dear ImGui ----

    bool prepare(ID3D11Device* device, ID3D11DeviceContext* context, float text_size)
    {
        static ID3D11Device* prepared_device;
        static float prepared_size;
        if (prepared_device == device && prepared_size == text_size) return true;
        if (!ImGui::GetCurrentContext())
        {
            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.IniFilename = io.LogFilename = nullptr;
            char font[MAX_PATH + 32];
            const UINT length = GetWindowsDirectoryA(font, MAX_PATH);
            strcpy_s(font + length, sizeof font - length, "\\Fonts\\segoeui.ttf");
            if (GetFileAttributesA(font) == INVALID_FILE_ATTRIBUTES || !io.Fonts->AddFontFromFileTTF(font, text_size)) io.Fonts->AddFontDefault();
        }
        if (prepared_device) ImGui_ImplDX11_Shutdown();
        prepared_device = nullptr;
        if (!ImGui_ImplDX11_Init(device, context)) return false;
        ImGuiStyle style;
        ImGui::StyleColorsDark(&style);
        style.ScaleAllSizes(text_size / 14);
        style.FontSizeBase = text_size;
        ImGui::GetStyle() = style;
        prepared_device = device;
        prepared_size = text_size;
        return true;
    }

    // ImGui restores the game's state itself, except for the drawing targets.
    void render(ID3D11DeviceContext* context, ID3D11RenderTargetView* picture)
    {
        ID3D11RenderTargetView* before[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT];
        ComPtr<ID3D11DepthStencilView> depth;
        context->OMGetRenderTargets(ARRAYSIZE(before), before, &depth);
        context->OMSetRenderTargets(1, &picture, nullptr);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        context->OMSetRenderTargets(ARRAYSIZE(before), before, depth.Get());
        for (auto* target : before) if (target) target->Release();
    }
}

void menu_show_message(const char* format, ...)
{
    va_list values;
    va_start(values, format);
    _vsnprintf_s(message, _TRUNCATE, format, values);
    va_end(values);
    message_until = GetTickCount64() + 2000;
}

void menu_frame(IDXGISwapChain* swap_chain, ID3D11DeviceContext* context)
{
    frames.add_now();
    DXGI_SWAP_CHAIN_DESC d = {};
    swap_chain->GetDesc(&d);
    static bool test = GetEnvironmentVariableA("PRIMAL_DLAA_TEST_MENU", nullptr, 0) != 0;
    static int test_frame = 0;
    if (test && ++test_frame == 30) open_or_close(true, d.OutputWindow);

    handle_keys(d.OutputWindow);
    dlaa_measure(input_menu_is_open() || settings().show_fps);
    const bool show_message = GetTickCount64() < message_until;
    if (!input_menu_is_open() && !show_message && !settings().show_fps) return;

    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11Texture2D> picture;
    ComPtr<ID3D11RenderTargetView> target;
    context->GetDevice(&device);
    if (FAILED(swap_chain->GetBuffer(0, IID_PPV_ARGS(&picture))) || FAILED(device->CreateRenderTargetView(picture.Get(), nullptr, &target))) return;
    D3D11_TEXTURE2D_DESC size;
    picture->GetDesc(&size);
    const float text_size = std::max(14.f, (float)(size.Height / 60));

    mod_is_drawing = true;
    if (prepare(device.Get(), context, text_size))
    {
        ImGuiIO& io = ImGui::GetIO();
        io.DisplaySize = ImVec2((float)size.Width, (float)size.Height);
        io.DeltaTime = std::clamp(frames.shown_ms / 1000, 0.001f, 0.1f);
        pass_mouse(d.OutputWindow, io.DisplaySize.x, io.DisplaySize.y);
        ImGui_ImplDX11_NewFrame();
        ImGui::NewFrame();
        if (settings().show_fps) draw_fps(text_size, io.DisplaySize.x);
        if (input_menu_is_open()) draw_menu(text_size);
        else if (show_message) draw_message(text_size);
        ImGui::Render();
        render(context, target.Get());
    }
    mod_is_drawing = false;
}
