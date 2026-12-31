#pragma once
#define NOMINMAX
#include <windows.h>
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <cstdint>
#include <string>
#include "matrix.h"

using Microsoft::WRL::ComPtr;

struct Size
{
    UINT width = 0, height = 0;
    bool operator==(const Size& other) const { return width == other.width && height == other.height; }
    bool operator!=(const Size& other) const { return !(*this == other); }
};

// log.cpp
void log_open(const std::wstring& folder);
void log_line(const char* format, ...);
const std::wstring& output_folder();  // primal_dlaa, next to the dll

bool game_is_in_front();
void* replace_entry(void** table, int slot, void* replacement);  // returns the old entry
bool replace_pointer(void** location, void* replacement, void** original = nullptr);

// main.cpp
void present_attach(IDXGISwapChain* swap_chain);  // from now on this swap chain calls our Present
void count_shown_picture();
LONG take_shown_pictures();  // since the last call; with frame generation more than the game draws

struct Jitter { float x = 0, y = 0; };  // render pixels; +x moves the picture right, +y down

// camera.cpp: replaces the game's two-position jitter by a longer sequence.
bool camera_wants(UINT bytes);
void camera_edit(float* numbers, UINT bytes);
void camera_begin_frame(Size render_size, Size screen, bool replace);
Jitter camera_jitter();             // what the main view of this frame really has
void camera_log_and_reset_counts();

// The camera that drew the world in the last frame, without jitter. For frame generation.
struct CameraView
{
    Matrix projection;                // from the camera's point of view to the screen
    Matrix view_projection;           // from the world to the screen; the camera is at 0,0,0
    Matrix previous_view_projection;  // the same for the frame before
    double position[3] = {}, previous_position[3] = {};
};
bool camera_last_view(CameraView& view);

// dlaa.cpp
bool dlaa_healthy();
const char* dlaa_failure();         // why it is not healthy
bool dlaa_is_active();              // ran in the last frame
void dlaa_measure(bool on);
float dlaa_gpu_ms();                // 0 = not known
void dlaa_picture_size(UINT& width, UINT& height);  // of the 3D picture; 0 = not seen yet
void dlaa_remember_depth(ID3D11DeviceContext* context);      // when the game computes camera motion
void dlaa_remember_color(ID3D11DeviceContext* context);      // input of the last SMAA pass
bool dlaa_replace_temporal_pass(ID3D11DeviceContext* context);  // true: done, the game's pass must be skipped
bool dlaa_end_frame();              // did it run in this frame?
bool dlaa_replace_copy(ID3D11DeviceContext* context);           // the same, for the game's copy to the screen
// The pause menu shows the last picture of the game, small and in the corner. These find it on its way to the screen.
bool dlaa_screen_is_empty();        // with a smaller 3D picture: nothing has filled the screen in this frame yet
bool dlaa_replace_still_picture(ID3D11DeviceContext* context);  // before a draw; true: done, skip it
void dlaa_enlarge_corner(ID3D11DeviceContext* context);         // after a draw
bool dlaa_replace_region_copy(ID3D11DeviceContext* context, ID3D11Resource* to, UINT x, UINT y, ID3D11Resource* from, const D3D11_BOX* box);
void dlaa_set_screen(Size screen);
Size dlaa_screen();
ID3D11Texture2D* dlaa_last_large_picture();  // of DLSS, stays while the game shows menus; may be nullptr
Size dlaa_render_size();            // 0x0 = not known yet
bool dlaa_is_enlarging();           // the 3D picture is smaller than the screen
float dlaa_texture_bias();          // a smaller picture needs sharper textures
void dlaa_restart_history();
constexpr char DLSS_MODELS[] = " JKLM";  // NVIDIA's names for them
constexpr int DLSS_MODEL_COUNT = 5;
char dlaa_model();                  // the one in use; 0 = none yet

// What DLAA used and made in the last frame. For frame generation.
struct FinishedFrame
{
    ID3D11Texture2D *depth = nullptr, *motion = nullptr, *result = nullptr;
    Size render_size, output_size;
    Jitter jitter;
    bool history_is_broken = false;
};
bool dlaa_last_frame(FinishedFrame& frame);

// Values that only the test build (build\test) reads from the environment. The mod for players has none of this.
#ifdef FOR_TESTS
inline bool test_value(const char* name, char* text, DWORD size) { const DWORD length = GetEnvironmentVariableA(name, text, size); return length && length < size; }
void test_save_shown_picture(IDXGISwapChain* swap_chain);  // test\test_pictures.cpp
#else
inline bool test_value(const char*, char*, DWORD) { return false; }
inline void test_save_shown_picture(IDXGISwapChain*) {}
#endif

// settings.cpp: primal_dlaa\settings.ini
struct Settings { bool dlaa = true; int sharpness = 4; float texture_bias = -0.5f; bool show_fps = false; int menu_key = VK_INSERT;
                  int frame_generation = 0;  // pictures added per real one: 0 = off, 1 = 2x ... 5 = 6x
                  bool spanish = false, log_streamline = false,
                       reflex_boost = true, reflex_at_mouse = true, low_latency = true;
                  int quality = 0;      // 0 DLAA, 1 quality, 2 balanced, 3 performance; needs a restart
                  int model = 0;        // of DLSS: 0 automatic, or a place in DLSS_MODELS
                  int dlss_starts = 0;  // without having reached 300 frames
                };
Settings& settings();
void settings_load();
void settings_save();

// Leaves a note in the settings while something risky starts, and removes it after 300 good frames.
// If the note is still there at the next start, the game must have crashed, and the risky part stays off.
class CrashGuard
{
public:
    explicit CrashGuard(const wchar_t* note) : note(note) {}
    bool crashed_last_time();  // also removes the note
    void begin();
    void count_good_frame();
    void end();
private:
    const wchar_t* note;
    bool running = false;
    int good_frames = 0;
};

// textures.cpp
bool textures_replace(UINT count, ID3D11SamplerState* const* samplers, ID3D11SamplerState** replaced);
void textures_bias_changed();

// hooks.cpp
void hooks_device(void** device_table);
void hooks_frame_ended(IDXGISwapChain* swap_chain, ID3D11DeviceContext* context);
