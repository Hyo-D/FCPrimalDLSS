#include "pacing.h"
#include "common.h"
#include <algorithm>
#include <intrin.h>

namespace
{
    volatile float wait = 0;                   // ms
    float longest = 0;
    double shown_at = 0, busy_at = 0;
    float usual_idle = -1, average_idle = 0;   // usual: without any wait of ours

    // Single frames are too uneven, so the wait changes once per group of frames.
    constexpr int GROUP = 16, LEFT_OUT = 2;
    float group[GROUP];
    int in_group = 0;
    bool given_up = false;

    // The probe: now and then the wait is halved for a few frames. If they get faster, the wait costs frames.
    constexpr int PROBE_EVERY = 300, PROBE_FRAMES = 20, PROBE_SKIPS = 6;
    int frames = 0, held_back = 0;
    float wait_before_probe = 0, highest = 100;
    double time_before_probe = 0;
    constexpr int KEPT = 31;
    double recent[KEPT] = {}, probed[PROBE_FRAMES] = {};
    int recent_at = 0, probed_count = 0;

    double median(const double* values, int count)
    {
        double sorted[KEPT];
        std::copy(values, values + count, sorted);
        std::sort(sorted, sorted + count);
        return sorted[count / 2];
    }

    // How long this thread has really worked, in ms. Waiting for another thread doesn't count.
    double busy_ms()
    {
        static double cycles_per_ms = 0;
        static ULONGLONG first_cycles = __rdtsc();
        static LARGE_INTEGER first_count = [] { LARGE_INTEGER c; QueryPerformanceCounter(&c); return c; }();
        LARGE_INTEGER count, frequency;
        QueryPerformanceCounter(&count);
        QueryPerformanceFrequency(&frequency);
        const double ms = (count.QuadPart - first_count.QuadPart) * 1000.0 / frequency.QuadPart;
        if (ms < 200) return -1;
        if (!cycles_per_ms) cycles_per_ms = (__rdtsc() - first_cycles) / ms;
        ULONG64 cycles = 0;
        QueryThreadCycleTime(GetCurrentThread(), &cycles);
        return cycles / cycles_per_ms;
    }

    double now_ms()
    {
        LARGE_INTEGER count, frequency;
        QueryPerformanceCounter(&count);
        QueryPerformanceFrequency(&frequency);
        return count.QuadPart * 1000.0 / frequency.QuadPart;
    }
}

float pacing_wait_ms() { return wait; }
float pacing_idle_ms() { return average_idle; }
void pacing_reset() { wait = 0; if (given_up) return; usual_idle = -1; highest = 100; held_back = frames = in_group = 0; }

void pacing_wait_before_mouse()
{
    const double ms = wait;
    if (ms < 0.1) return;
    const double end = now_ms() + ms;
    static const HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (timer && ms > 1)  // the timer is not exact, the rest is waited for in a loop
    {
        LARGE_INTEGER duration;
        duration.QuadPart = -(LONGLONG)((ms - 0.7) * 10000);
        if (SetWaitableTimer(timer, &duration, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(timer, 50);
    }
    while (now_ms() < end) YieldProcessor();
}

// Returns true while a probe is running.
static bool probe(double frame_ms)
{
    if (held_back && --held_back == 0) highest = 100;
    // The first check comes early, while the wait is still short.
    static bool checked = false;
    if (!checked && wait >= 2.5f && recent_at >= KEPT && frames < PROBE_EVERY - 1) frames = PROBE_EVERY - 1;
    if (++frames < PROBE_EVERY)
    {
        recent[recent_at++ % KEPT] = frame_ms;
        return false;
    }
    if (frames == PROBE_EVERY)
    {
        // A short wait costs little, and its effect would be lost in the noise.
        if (wait < 2.5f || recent_at < KEPT) { frames = 0; return false; }
        wait_before_probe = wait;
        time_before_probe = median(recent, KEPT);
        probed_count = 0;
        wait = wait / 2;
        return true;
    }
    const int step = frames - PROBE_EVERY;
    if (step > PROBE_SKIPS) probed[probed_count++] = frame_ms;
    if (step < PROBE_FRAMES) return true;

    frames = 0;
    const double faster = time_before_probe - median(probed, probed_count);
    const bool costs_frames = faster > wait_before_probe * 0.5 * 0.4;
    static int times_too_costly = 0;
    checked = true;
    times_too_costly = costs_frames ? times_too_costly + 1 : 0;
    static int times_logged = 0;
    if (times_logged++ < 30)
        log_line("pacing: %.1f ms per frame with a wait of %.1f ms, %.1f with half of it%s", time_before_probe, wait_before_probe,
                 time_before_probe - faster, costs_frames ? times_too_costly > 1 ? ", so there is no more waiting" : ", so it is shortened" : "");
    if (times_too_costly > 1) { wait = highest = 0; held_back = 1 << 30; given_up = true; }
    else if (costs_frames) { highest = wait_before_probe / 2; held_back = 900; }  // stay low for a while
    else wait = wait_before_probe;
    return false;
}

void pacing_before_present()
{
    if (!shown_at) return;
    const double busy = busy_ms(), worked = busy - busy_at, passed = now_ms() - shown_at;
    if (busy < 0 || busy_at < 0) return;
    const float idle = (float)std::max(passed - worked, 0.0);
    if (passed > 150) { pacing_reset(); return; }  // a loading pause
    average_idle = average_idle * 0.95f + idle * 0.05f;
    if (probe(passed)) { in_group = 0; return; }

    group[in_group++] = idle;
    if (in_group < GROUP) return;
    in_group = 0;
    std::sort(group, group + GROUP);
    float mean = 0;
    for (int i = 0; i < GROUP - LEFT_OUT; ++i) mean += group[i] / (GROUP - LEFT_OUT);

    if (usual_idle < 0 || mean < usual_idle) usual_idle = mean;
    else if (wait <= 0) usual_idle += (mean - usual_idle) * 0.5f;
    const float too_long = mean - usual_idle;

    // Aim for a tiny pause of the drawing thread: then no finished work is waiting for it, at a cost of about 2 % FPS.
    constexpr float AIM = 0.25f;
    const float change = std::clamp((AIM - too_long) * (too_long > AIM ? 0.7f : 3.f), -8.f, 0.8f);
    wait = std::max(0.f, std::min({ wait + change, longest, highest }));
}

void pacing_frame_shown(double frame_ms)
{
    longest = (float)std::min(frame_ms * 0.9, 25.0);
    shown_at = now_ms();
    busy_at = busy_ms();
}
