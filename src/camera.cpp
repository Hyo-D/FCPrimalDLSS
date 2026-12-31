// With SMAA on, the game moves its camera by +-0.25 pixels, alternating between two positions, and
// all its matrices agree on it. DLAA needs many positions. So wherever a matrix contains exactly
// the game's jitter, it is replaced by ours. Everything else (shadow cameras, other views) stays.
//
// Matrices are stored in rows: clip.x = dot(row 0, position). Moving the picture by d means
// row0 += d * row3, and for the inverse matrix column3 -= d * column0.
#include "common.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace
{
    // CViewportShaderParameterProvider, positions in floats
    constexpr UINT VIEW_BYTES = 1024, INVERSE_BYTES = 256;
    constexpr int INV_PROJECTION = 0, PROJECTION = 32, VIEW_PROJECTION = 64, VIEWROT_PROJECTION = 80, VIEWPORT_SIZE = 160, MOTION_OFFSETS = 212;
    constexpr int PREVIOUS_VIEWROT_PROJECTION = 96, POSITION = 168, PREVIOUS_POSITION = 172, WORLD_Z_OFFSET = 218;
    constexpr int POSITIONS = 16;  // for DLAA; a smaller picture needs more
    int positions = POSITIONS;

    float width = 1, height = 1;
    bool replacing = false;
    int position = 0;
    Jitter wanted, actual;
    int views, inverses;

    float halton(int i, int base)
    {
        float result = 0, f = 1;
        for (; i > 0; i /= base) { f /= base; result += f * (i % base); }
        return result;
    }

    bool is_game_jitter(double x, double y) { return fabs(fabs(x) - 0.25) < 0.01 && fabs(x + y) < 0.01; }

    // Pixels to clip space
    float clip_x(double pixels) { return (float)(2 * pixels / width); }
    float clip_y(double pixels) { return (float)(-2 * pixels / height); }

    void move(float* m, float dx, float dy)
    {
        for (int i = 0; i < 4; ++i) { m[i] += dx * m[12 + i]; m[4 + i] += dy * m[12 + i]; }
    }
    void move_inverse(float* m, float dx, float dy)
    {
        for (int row = 0; row < 4; ++row) m[row * 4 + 3] -= dx * m[row * 4] + dy * m[row * 4 + 1];
    }

    bool invert(const float* in, double out[4][4])
    {
        double w[4][8] = {};
        for (int r = 0; r < 4; ++r) { for (int c = 0; c < 4; ++c) w[r][c] = in[r * 4 + c]; w[r][r + 4] = 1; }
        for (int c = 0; c < 4; ++c)
        {
            int best = c;
            for (int r = c + 1; r < 4; ++r) if (fabs(w[r][c]) > fabs(w[best][c])) best = r;
            if (!(fabs(w[best][c]) > 1e-30) || !std::isfinite(w[best][c])) return false;
            if (best != c) for (int i = 0; i < 8; ++i) { const double t = w[c][i]; w[c][i] = w[best][i]; w[best][i] = t; }
            const double d = w[c][c];
            for (double& v : w[c]) v /= d;
            for (int r = 0; r < 4; ++r)
            {
                if (r == c) continue;
                const double f = w[r][c];
                for (int i = 0; i < 8; ++i) w[r][i] -= f * w[c][i];
            }
        }
        for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c) out[r][c] = w[r][c + 4];
        return true;
    }

    // ---- For frame generation ----

    CameraView seen, last;
    bool has_seen = false, has_last = false;

    void read_matrix(const float* from, Matrix& to, double dx, double dy)
    {
        for (int i = 0; i < 16; ++i) to.at[i / 4][i % 4] = from[i];
        for (int i = 0; i < 4; ++i) { to.at[0][i] += dx * to.at[3][i]; to.at[1][i] += dy * to.at[3][i]; }
    }

    // The weapon has a camera of its own, which the game marks with an offset. If several are left, take the widest.
    void remember_view(const float* n, double x, double y)
    {
        if (n[WORLD_Z_OFFSET] != 0 || (has_seen && fabs(n[PROJECTION]) >= seen.projection.at[0][0])) return;
        read_matrix(n + PROJECTION, seen.projection, 2 * -x / width, -2 * -y / height);
        read_matrix(n + VIEWROT_PROJECTION, seen.view_projection, 2 * -x / width, -2 * -y / height);
        read_matrix(n + PREVIOUS_VIEWROT_PROJECTION, seen.previous_view_projection, 0, 0);  // has no jitter
        for (int i = 0; i < 3; ++i) { seen.position[i] = n[POSITION + i]; seen.previous_position[i] = n[PREVIOUS_POSITION + i]; }
        has_seen = true;
    }

    void edit_view(float* n)
    {
        const float* p = n + PROJECTION;
        if (p[12] != 0 || p[13] != 0 || p[14] != -1 || p[15] != 0) return;  // not a perspective camera
        const double x = -p[2] * width / 2, y = p[6] * height / 2;
        if (!is_game_jitter(x, y))
        {
            // Does it have the jitter for its own, different size? Then the game draws at a lower resolution.
            const float w = n[VIEWPORT_SIZE], h = n[VIEWPORT_SIZE + 1];
            const double own_x = -p[2] * w / 2, own_y = p[6] * h / 2;
            if ((w == width && h == height) || !is_game_jitter(own_x, own_y)) return;
            actual = { (float)own_x, (float)own_y };
            static float logged_width = 0;
            if (logged_width != w) { logged_width = w; log_line("the main camera draws %.0fx%.0f, the screen has %.0fx%.0f", w, h, width, height); }
            return;
        }
        remember_view(n, x, y);
        if (!replacing) { actual = { (float)x, (float)y }; return; }

        const float dx = clip_x(wanted.x - x), dy = clip_y(wanted.y - y);
        move(n + PROJECTION, dx, dy);
        move(n + VIEW_PROJECTION, dx, dy);
        move(n + VIEWROT_PROJECTION, dx, dy);
        move_inverse(n + INV_PROJECTION, dx, dy);
        // The game subtracts this from the pixel position when it computes how far objects moved.
        if (is_game_jitter(n[MOTION_OFFSETS], n[MOTION_OFFSETS + 1])) { n[MOTION_OFFSETS] = wanted.x; n[MOTION_OFFSETS + 1] = wanted.y; }
        actual = wanted;
        ++views;
    }

    void edit_inverse(float* n)
    {
        double m[4][4];
        if (!replacing || !invert(n, m)) return;
        const double scale = m[3][0] * m[3][0] + m[3][1] * m[3][1] + m[3][2] * m[3][2];
        if (!(scale > 1e-12)) return;
        double x = 0, y = 0;
        for (int i = 0; i < 3; ++i) { x += m[0][i] * m[3][i]; y += m[1][i] * m[3][i]; }
        x = x / scale * width / 2;
        y = -y / scale * height / 2;
        if (!is_game_jitter(x, y)) return;
        move_inverse(n, clip_x(wanted.x - x), clip_y(wanted.y - y));
        ++inverses;
    }
}

bool camera_wants(UINT bytes) { return bytes == VIEW_BYTES || (replacing && bytes == INVERSE_BYTES); }

void camera_edit(float* numbers, UINT bytes)
{
    if (bytes == VIEW_BYTES) edit_view(numbers);
    else if (bytes == INVERSE_BYTES) { edit_inverse(numbers); edit_inverse(numbers + 16); }
}

void camera_begin_frame(Size render_size, Size screen, bool replace)
{
    width = (float)render_size.width;
    height = (float)render_size.height;
    const float scale = screen.width / width;
    positions = std::max(POSITIONS, (int)(8 * scale * scale + 0.5f));
    replacing = replace;
    last = seen;
    has_last = has_seen;
    has_seen = false;
    position = position % positions + 1;
    wanted = { halton(position, 2) - 0.5f, halton(position, 3) - 0.5f };
    actual = {};
}

bool camera_last_view(CameraView& view) { view = last; return has_last; }

Jitter camera_jitter() { return actual; }

void camera_log_and_reset_counts()
{
    log_line("  camera buffers changed since the last line: %d views, %d inverse matrices", views, inverses);
    views = inverses = 0;
}
