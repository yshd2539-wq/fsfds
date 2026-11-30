#include "entity_reader.h"
#include "config.h"
#include "gaster_math.h"
#include "overlay.h"
#include <windows.h>
#include <cmath>
#include <cstdlib>
#include <vector>
#include <limits>

// EAC vector: SendInput only — no WriteProcessMemory, no driver.
// Input looks like real input to EAC.
// Server-side vector: aim angle jump per tick is visible. All timing
// and smoothing values are [UNCALIBRATED] — tune to server tolerance before shipping.

static constexpr float PI = 3.14159265f;
static constexpr float DEG2RAD = PI / 180.f;

// ── Humanized jitter state ────────────────────────────────────────────────────
// Adds per-frame noise to mouse delta to avoid perfect-angle signature.
// Magnitude is [UNCALIBRATED].
static float jitter_phase = 0.f;

static Vec2 humanized_delta(Vec2 raw, const AimConfig& cfg) {
    jitter_phase += 0.37f; // arbitrary phase increment
    float jx = cfg.jitter_x * std::sinf(jitter_phase * 1.1f);
    float jy = cfg.jitter_y * std::cosf(jitter_phase * 0.9f);
    return {raw.x + jx, raw.y + jy};
}

// ── SendInput wrapper ─────────────────────────────────────────────────────────
static void send_mouse_move(int dx, int dy) {
    INPUT inp{};
    inp.type           = INPUT_MOUSE;
    inp.mi.dwFlags     = MOUSEEVENTF_MOVE;
    inp.mi.dx          = dx;
    inp.mi.dy          = dy;
    SendInput(1, &inp, sizeof(INPUT));
}

// ── Angle math ────────────────────────────────────────────────────────────────
// Convert world-space delta to screen pixel delta.
// fov_v: vertical FOV in degrees, sw/sh: screen dims.
static Vec2 world_to_aim_delta(Vec3 target_w, Vec3 cam_pos, Quat cam_rot,
                                float fov_v_deg, int sw, int sh)
{
    // Direction to target in world space
    Vec3 dir = {target_w.x - cam_pos.x,
                target_w.y - cam_pos.y,
                target_w.z - cam_pos.z};
    float dist = dir.len();
    if (dist < 0.01f) return {0.f, 0.f};

    // Rotate into camera space: q^-1 * dir
    // Camera quaternion is Unity's (y-up, left-handed z)
    Quat qi = {-cam_rot.x, -cam_rot.y, -cam_rot.z, cam_rot.w};
    Vec3 local = qi.rotate(dir);
    // local.x = right, local.y = up, local.z = forward
    if (local.z <= 0.f) return {0.f, 0.f};

    // Tangent angles
    float tan_x = local.x / local.z;
    float tan_y = local.y / local.z;

    // Screen pixel per unit tangent
    float fov_v_rad = fov_v_deg * DEG2RAD;
    float half_h    = (float)sh * 0.5f;
    float half_w    = (float)sw * 0.5f;
    float scale_y   = half_h / std::tanf(fov_v_rad * 0.5f);
    float scale_x   = scale_y; // square pixels assumed

    return {tan_x * scale_x, -tan_y * scale_y}; // -y: Unity up = screen up
}

// ── FOV check ────────────────────────────────────────────────────────────────
static bool in_fov(Vec2 pixel_delta, float fov_px) {
    return pixel_delta.x * pixel_delta.x + pixel_delta.y * pixel_delta.y
           <= fov_px * fov_px;
}

// ── Main aim update ───────────────────────────────────────────────────────────
// Called every frame from main loop.
// fov_v_deg: camera vertical FOV — read from game or hardcoded [UNCALIBRATED].
static constexpr float CAMERA_FOV_DEG = 60.f; // [UNCALIBRATED] — read from game ideally

void aim_update(const std::vector<PlayerData>& players,
                const PlayerData& local,
                const CameraData& cam)
{
    auto& cfg = Config::get().aim;
    auto& ov  = Overlay::get();
    int sw = ov.width(), sh = ov.height();

    // ── Focus gate: overlay or game must be foreground
    if (!ov.is_active()) return;

    // ── Activation key: check immediately before every emit
    bool key_down = (GetAsyncKeyState(cfg.hold_key) & 0x8000) != 0;
    if (!cfg.enabled || !key_down) return;

    // ── Find closest player within FOV
    Vec2  best_delta = {0.f, 0.f};
    float best_dist  = std::numeric_limits<float>::max();
    bool  found      = false;

    float fov_px = std::tanf(cfg.fov * DEG2RAD * 0.5f)
                   * ((float)sh / std::tanf(CAMERA_FOV_DEG * DEG2RAD * 0.5f));

    for (const auto& p : players) {
        if (!p.is_valid || p.is_dead) continue;
        if (cfg.vis_check && !p.is_valid) continue; // extend: add LOS check if available

        // Aim at head
        Vec3 aim_w = {p.position.x, p.position.y + 1.65f, p.position.z};

        Vec2 delta = world_to_aim_delta(aim_w, cam.position, cam.rotation,
                                        CAMERA_FOV_DEG, sw, sh);
        if (!in_fov(delta, fov_px)) continue;

        float d2 = delta.x*delta.x + delta.y*delta.y;
        if (d2 < best_dist) {
            best_dist  = d2;
            best_delta = delta;
            found      = true;
        }
    }

    if (!found) return;

    // ── Smooth: lerp toward target, 1/smoothing fraction per frame
    // Smoothing is [UNCALIBRATED]: higher = slower = more human, but may miss fast movers.
    float smooth = cfg.smoothing < 1.f ? 1.f : cfg.smoothing;
    Vec2 move = {best_delta.x / smooth, best_delta.y / smooth};

    // ── Humanize
    move = humanized_delta(move, cfg);

    // ── Clamp to avoid server-detectable large angle jumps [UNCALIBRATED]
    static constexpr float MAX_MOVE_PX = 25.f; // pixels per frame [UNCALIBRATED]
    float mag = std::sqrt(move.x*move.x + move.y*move.y);
    if (mag > MAX_MOVE_PX) {
        move.x = move.x / mag * MAX_MOVE_PX;
        move.y = move.y / mag * MAX_MOVE_PX;
    }

    // ── Re-check key right before emitting
    if (!(GetAsyncKeyState(cfg.hold_key) & 0x8000)) return;

    int dx = (int)std::round(move.x);
    int dy = (int)std::round(move.y);
    if (dx == 0 && dy == 0) return;
    send_mouse_move(dx, dy);
}

// ── Key release safety ────────────────────────────────────────────────────────
// Called on shutdown or focus loss to ensure no held key/button is left down.
void aim_release_held() {
    // SendInput aimed with MOUSEEVENTF_MOVE only — no button holds — nothing to release.
    // If you later add MOUSEEVENTF_LEFTDOWN, add release here.
}
