#include "common.h"
#include <algorithm>
#include <cstdlib>

static std::wstring path() { return output_folder() + L"\\settings.ini"; }
static Settings settings_;
Settings& settings() { return settings_; }

static float read(const wchar_t* name, float normal, float low, float high)
{
    wchar_t text[32];
    GetPrivateProfileStringW(L"dlaa", name, L"", text, 32, path().c_str());
    return text[0] ? std::clamp((float)_wtof(text), low, high) : normal;
}

static void write(const wchar_t* name, const wchar_t* format, double value)
{
    wchar_t text[32];
    swprintf_s(text, format, value);
    WritePrivateProfileStringW(L"dlaa", name, text, path().c_str());
}

void settings_load()
{
    settings_.dlaa = read(L"enabled", 1, 0, 1) != 0;
    settings_.sharpness = (int)read(L"sharpness", 4, 0, 10);
    settings_.texture_bias = read(L"texture_bias", -0.5f, -2, 0);
    settings_.show_fps = read(L"show_fps", 0, 0, 1) != 0;
    settings_.menu_key = (int)read(L"menu_key", VK_INSERT, 1, 254);
    wchar_t language[8];
    GetPrivateProfileStringW(L"dlaa", L"language", L"en", language, 8, path().c_str());
    settings_.spanish = _wcsicmp(language, L"es") == 0;
    const int times = (int)read(L"framegen", 0, 0, 6);  // the file says 2 for 2x; 1 is from older versions and means the same
    settings_.frame_generation = times == 1 ? 1 : std::max(times - 1, 0);
    settings_.log_streamline = read(L"framegen_log", 0, 0, 1) != 0;
    settings_.reflex_boost = read(L"reflex_boost", 1, 0, 1) != 0;
    settings_.reflex_at_mouse = read(L"reflex_at_mouse", 1, 0, 1) != 0;
    settings_.low_latency = read(L"low_latency", 1, 0, 1) != 0;
    settings_.quality = (int)read(L"quality", 0, 0, 3);
    wchar_t model[8];
    GetPrivateProfileStringW(L"dlaa", L"model", L"auto", model, 8, path().c_str());
    settings_.model = 0;
    for (int i = 1; i < DLSS_MODEL_COUNT; ++i) if (towupper(model[0]) == DLSS_MODELS[i] && !model[1]) settings_.model = i;
    settings_.dlss_starts = (int)read(L"dlss_starts", 0, 0, 100);
    settings_save();  // so that all of them can be found in the file
    log_line("DLAA %d, sharpness %d of 10, texture bias %.2f, menu key %d, quality %d", settings_.dlaa, settings_.sharpness, settings_.texture_bias, settings_.menu_key, settings_.quality);
}

void settings_save()
{
    write(L"enabled", L"%.0f", settings_.dlaa);
    write(L"sharpness", L"%.0f", settings_.sharpness);
    write(L"texture_bias", L"%.2f", settings_.texture_bias);
    write(L"show_fps", L"%.0f", settings_.show_fps);
    write(L"menu_key", L"%.0f", settings_.menu_key);
    write(L"framegen", L"%.0f", settings_.frame_generation ? settings_.frame_generation + 1 : 0);
    write(L"quality", L"%.0f", settings_.quality);
    const wchar_t model[2] = { (wchar_t)DLSS_MODELS[settings_.model] };
    WritePrivateProfileStringW(L"dlaa", L"model", settings_.model ? model : L"auto", path().c_str());
    write(L"dlss_starts", L"%.0f", settings_.dlss_starts);
    write(L"low_latency", L"%.0f", settings_.low_latency);
    write(L"reflex_boost", L"%.0f", settings_.reflex_boost);
    WritePrivateProfileStringW(L"dlaa", L"language", settings_.spanish ? L"es" : L"en", path().c_str());
}

bool CrashGuard::crashed_last_time()
{
    if (read(note, 0, 0, 1) == 0) return false;
    write(note, L"%.0f", 0);
    return true;
}
void CrashGuard::begin() { running = true; good_frames = 0; write(note, L"%.0f", 1); }
void CrashGuard::count_good_frame() { if (running && ++good_frames > 300) end(); }
void CrashGuard::end() { if (running) { running = false; write(note, L"%.0f", 0); } }
