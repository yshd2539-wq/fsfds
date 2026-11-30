// Aimbot. Catalog 2026.11.23.11.50.55
//
// EAC surface: none in the game process. Read-only handle, no writes, no
// injection, no threads. The only thing that leaves this file is
// SendInput(MOUSEEVENTF_MOVE) — relative moves, never button events.
//
// What the server can still see, and what controls it:
//   angle delta per tick  -> cfg.max_move_px, the knob that matters
//   input rate            -> one SendInput per frame at most, skipped when idle
//   aim trend             -> humanisation widens the variance, it cannot hide
//                            the fact that the crosshair converges on heads.
//                            Nothing short of missing on purpose fixes that.
//
// Targeting: nearest to crosshair inside the FOV cone, with a hysteresis lock so
// it doesn't flip between two players a pixel apart. Bone blends chest->head with
// distance. Smoothing keeps a sub-pixel accumulator so slow moves aren't eaten by
// integer truncation.
//
// Screen projection comes from the same view-projection matrix the ESP uses,
// passed in from main. That matters: this file used to roll its own camera-space
// tangent projection with its own quaternion convention and its own copy of the
// camera FOV, so the aim could be wrong in a way the ESP wasn't — and calibrating
// one did nothing for the other.

#include "entity_reader.h"
#include "config.h"
#include "gaster_math.h"
#include "overlay.h"

#include <windows.h>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <vector>
#include <limits>
#include <cstring>
#include <algorithm>

// ── Constants ─────────────────────────────────────────────────────────────────
static constexpr float PI      = 3.14159265f;
static constexpr float DEG2RAD = PI / 180.f;

// ── Tuning. None of these are measured yet. ──────────────────────────────────
// Aim points, metres above the player's origin.
static constexpr float HEAD_HEIGHT_M   = 1.72f; // [UNCALIBRATED]
static constexpr float CHEST_HEIGHT_M  = 1.25f; // [UNCALIBRATED]

// Blend chest->head across this distance band. Closer than NEAR = chest (bigger
// target, less obvious); past FAR = head.
static constexpr float BONE_TRANSITION_NEAR = 15.f; // [UNCALIBRATED]
static constexpr float BONE_TRANSITION_FAR  = 60.f; // [UNCALIBRATED]

// A challenger has to beat the locked target's screen distance by this factor
// before we switch, otherwise two players near the crosshair cause a flicker.
static constexpr float TARGET_LOCK_HYSTERESIS = 0.6f;

// Frames with no valid target before the lock is dropped.
static constexpr int TARGET_LOCK_MAX_FRAMES = 90; // ~1.5 s at 60 fps

// ── Per-weapon profiles ───────────────────────────────────────────────────────
// Empty apart from the default until real weapon ids come out of the dump.
// jitter_x/y of 0 means "use the config value".
struct WeaponProfile {
    int32_t weapon_id;      // -1 = default
    float   fov_scale;
    float   smooth_scale;
    float   jitter_x;
    float   jitter_y;
    float   max_move_scale; // scales cfg.max_move_px
};

static const WeaponProfile WEAPON_PROFILES[] = {
    //  id   fov   smooth  jx    jy    maxmove
    {  -1,  1.0f,  1.0f,  0.f,  0.f,  1.0f }, // default [UNCALIBRATED]
};
static constexpr int WEAPON_PROFILE_COUNT =
    (int)(sizeof(WEAPON_PROFILES) / sizeof(WEAPON_PROFILES[0]));

static const WeaponProfile& get_weapon_profile(int32_t weapon_id) {
    for (int i = 0; i < WEAPON_PROFILE_COUNT; ++i)
        if (WEAPON_PROFILES[i].weapon_id == weapon_id)
            return WEAPON_PROFILES[i];
    return WEAPON_PROFILES[0];
}

// Clamped so a stall or a breakpoint doesn't turn into one huge move.
static float get_frame_dt_s() {
    static ULONGLONG last_tick = GetTickCount64();
    ULONGLONG now = GetTickCount64();
    float dt = (float)(now - last_tick) * 0.001f;
    last_tick = now;
    if (dt < 0.0001f) dt = 0.0001f;
    if (dt > 0.1f)    dt = 0.1f;
    return dt;
}

struct HumanState {
    // slow breath sine; phases start apart so X and Y don't move together
    double breath_phase_x = 0.0;
    double breath_phase_y = 0.3;

    // finger noise, random walk
    float noise_x = 0.f;
    float noise_y = 0.f;

    // extra pixels we're currently past the target, decaying back
    float overshoot_x = 0.f;
    float overshoot_y = 0.f;
    bool  overshoot_armed = false;

    // fractional pixels carried between frames
    float acc_x = 0.f;
    float acc_y = 0.f;

    void reset_on_acquire() {
        overshoot_armed = true;
        acc_x = acc_y = 0.f;
    }

    void reset_on_release() {
        acc_x = acc_y = 0.f;
        overshoot_x = overshoot_y = 0.f;
        overshoot_armed = false;
    }
};

struct LockState {
    uintptr_t locked_ptr    = 0;  // target's server_model
    int32_t   locked_entity = -1;
    int       lock_frames   = 0;
    int       lost_frames   = 0;  // consecutive frames with no valid target
};

static HumanState g_human{};
static LockState  g_lock{};

// LCG, seeded fixed. Good enough for per-frame noise, not for anything else.
static uint32_t g_rng_state = 0x13371337u;
static float rng_f11() {
    g_rng_state = g_rng_state * 1664525u + 1013904223u;
    uint32_t v = (g_rng_state >> 9) | 0x3F800000u; // [1,2)
    float f;
    memcpy(&f, &v, sizeof(f));
    return (f - 1.5f) * 2.f;                        // -> [-1,1)
}

// chest up close, head at range, lerped across the band
static Vec3 select_aim_bone(const PlayerData& p, float dist_m) {
    float t = (dist_m - BONE_TRANSITION_NEAR) / (BONE_TRANSITION_FAR - BONE_TRANSITION_NEAR);
    t = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
    float h = CHEST_HEIGHT_M + t * (HEAD_HEIGHT_M - CHEST_HEIGHT_M);
    return { p.position.x, p.position.y + h, p.position.z };
}

// ── FOV cone, degrees -> pixel radius ─────────────────────────────────────────
// Shared with the ESP's FOV ring (esp.cpp forward-declares this) so the circle
// on screen is the actual lock boundary and not a second guess at it.
// Reads camera_fov from config, so calibrating it fixes the aim and the ring at
// the same time.
float aim_fov_to_px(float fov_deg, float screen_h) {
    const float cam_fov = Config::get().view.camera_fov;
    if (screen_h < 1.f || cam_fov < 1.f || cam_fov > 179.f) return 0.f;
    float tan_aim = std::tan(fov_deg * DEG2RAD * 0.5f);
    float tan_cam = std::tan(cam_fov * DEG2RAD * 0.5f);
    if (tan_cam < 1e-6f) return 0.f;
    return tan_aim / tan_cam * screen_h * 0.5f;
}

// ── Where a world point lands on screen, and how far that is from the crosshair
// Projection comes from the caller's view-projection matrix — the same one the
// ESP boxes use. If the boxes sit on players, the aim is pointing at them too.
// Returns false when the point is behind the camera or projects to nonsense.
static bool target_screen_delta(const Matrix4x4& vp, const Vec3& world,
                                float sw, float sh, Vec2& out_delta)
{
    Vec2 s;
    if (!vp.world_to_screen(world, sw, sh, s)) return false;
    if (!std::isfinite(s.x) || !std::isfinite(s.y)) return false;

    // Reject absurd projections: near the clip plane the divide blows up and a
    // target just off-camera can read as thousands of pixels away.
    const float limit = (sw + sh) * 4.f;
    if (std::fabs(s.x) > limit || std::fabs(s.y) > limit) return false;

    out_delta = { s.x - sw * 0.5f, s.y - sh * 0.5f };
    return true;
}

static bool in_fov_px(const Vec2& delta, float fov_px) {
    return (delta.x * delta.x + delta.y * delta.y) <= (fov_px * fov_px);
}

// Best target in the cone, or null. Updates g_lock. The returned pointer is
// into `players` and is only good for this frame.
static const PlayerData* select_target(
    const std::vector<PlayerData>& players,
    const CameraData& cam,
    const Matrix4x4& vp,
    const AimConfig& cfg,
    float fov_px,
    float sw, float sh)
{
    // One projection per candidate. The locked target gets a wider cone to stay
    // in (so a small flick doesn't drop it) and a discounted score (so a
    // challenger has to be clearly better to steal it).
    const PlayerData* best_p = nullptr;
    float best_score = std::numeric_limits<float>::max();
    const float keep_fov_px = fov_px / TARGET_LOCK_HYSTERESIS;

    for (const auto& p : players) {
        if (!p.is_valid) continue;
        if (p.is_dead && !cfg.target_dead) continue;

        float dist_m = (p.position - cam.position).length();
        if (dist_m > cfg.max_distance) continue;

        Vec3 bone = select_aim_bone(p, dist_m);
        Vec2 delta;
        if (!target_screen_delta(vp, bone, sw, sh, delta)) continue;

        const bool is_locked = (g_lock.locked_ptr != 0 && p.server_model == g_lock.locked_ptr);
        if (!in_fov_px(delta, is_locked ? keep_fov_px : fov_px)) continue;

        float d2    = delta.x * delta.x + delta.y * delta.y;
        float score = is_locked ? d2 * (TARGET_LOCK_HYSTERESIS * TARGET_LOCK_HYSTERESIS) : d2;
        if (score < best_score) { best_score = score; best_p = &p; }
    }

    if (best_p) {
        if (best_p->server_model != g_lock.locked_ptr) {
            g_human.reset_on_acquire();   // arms the overshoot
            g_lock.locked_ptr    = best_p->server_model;
            g_lock.locked_entity = best_p->entity_id;
            g_lock.lock_frames   = 0;
        } else {
            g_lock.lock_frames++;
        }
        g_lock.lost_frames = 0;
    } else if (g_lock.locked_ptr && ++g_lock.lost_frames > TARGET_LOCK_MAX_FRAMES) {
        g_lock = {};
        g_human.reset_on_release();
    }

    return best_p;
}

// `raw` is this frame's intended move; `remaining` is how far off target we
// still are. The jitter is scaled by how much work is left: once the crosshair
// is on the target everything here collapses to ~0 and no input is emitted.
// Without that, a held aim key produced a steady 60 moves/s forever, which is a
// far louder pattern than the aim itself.
static Vec2 apply_humanization(Vec2 raw, float remaining_px, const AimConfig& cfg,
                                const WeaponProfile& prof, float dt)
{
    float jx = prof.jitter_x > 0.f ? prof.jitter_x : cfg.jitter_x;
    float jy = prof.jitter_y > 0.f ? prof.jitter_y : cfg.jitter_y;

    // 0 on target, 1 once we're a good flick away
    float activity = remaining_px / 40.f; // [UNCALIBRATED]
    if (activity > 1.f) activity = 1.f;
    if (activity < 0.f) activity = 0.f;
    jx *= activity;
    jy *= activity;

    float mag = std::sqrt(raw.x * raw.x + raw.y * raw.y);

    // Breath: slow sine, phase advanced by time so frame rate doesn't change it
    g_human.breath_phase_x += dt * 0.28 * PI; // [UNCALIBRATED]
    g_human.breath_phase_y += dt * 0.31 * PI; // slightly off X so they don't sync
    float breath_x = jx * (float)std::sin(g_human.breath_phase_x);
    float breath_y = jy * (float)std::cos(g_human.breath_phase_y);

    // Finger noise: random walk with mean reversion so it can't drift away
    float cap = cfg.max_move_px > 0.f ? cfg.max_move_px : 18.f;
    float noise_scale = 0.15f + 0.08f * (mag / cap); // [UNCALIBRATED]
    g_human.noise_x = (g_human.noise_x + rng_f11() * jx * noise_scale) * 0.70f;
    g_human.noise_y = (g_human.noise_y + rng_f11() * jy * noise_scale) * 0.70f;

    // Overshoot once on acquisition, then decay back over ~15 frames
    if (g_human.overshoot_armed && mag > 0.5f) {
        float frac = 0.20f + rng_f11() * 0.07f; // [UNCALIBRATED]
        g_human.overshoot_x = raw.x * frac;
        g_human.overshoot_y = raw.y * frac;
        g_human.overshoot_armed = false;
    }
    g_human.overshoot_x *= 0.87f; // [UNCALIBRATED]
    g_human.overshoot_y *= 0.87f;

    return {
        raw.x + breath_x + g_human.noise_x + g_human.overshoot_x,
        raw.y + breath_y + g_human.noise_y + g_human.overshoot_y
    };
}

// ── Activation key state ──────────────────────────────────────────────────────
// GetAsyncKeyState reports PHYSICAL mouse buttons: VK_RBUTTON is always the
// right-hand physical button, regardless of the user's primary-button setting.
// Windows swaps the buttons when posting messages, not in the async state.
// If the user has swapped buttons (left-handed), the physical button that acts
// as "aim down sights" in-game is VK_LBUTTON instead, so mirror that here.
// Any non-mouse VK (keyboard binds) is read as-is.
//
// EAC vector: none — GetAsyncKeyState reads the local input state of our own
// process. No hooks, no game-process access, no injected code.
static bool aim_key_down(int vk) {
    if (vk == VK_RBUTTON || vk == VK_LBUTTON) {
        const bool swapped = GetSystemMetrics(SM_SWAPBUTTON) != 0;
        if (swapped) vk = (vk == VK_RBUTTON) ? VK_LBUTTON : VK_RBUTTON;
    }
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

// ── SendInput wrapper ─────────────────────────────────────────────────────────
// EAC vector: MOUSEEVENTF_MOVE only — no button down/up events.
// Raw value = 0 means system mouse accel is used unless MOUSEEVENTF_MOVE is used.
// We always set MOUSEEVENTF_MOVE, which is relative and not affected by pointer speed.
static void send_mouse_move(int dx, int dy) {
    INPUT inp{};
    inp.type       = INPUT_MOUSE;
    inp.mi.dwFlags = MOUSEEVENTF_MOVE;
    inp.mi.dx      = static_cast<LONG>(dx);
    inp.mi.dy      = static_cast<LONG>(dy);
    SendInput(1, &inp, sizeof(INPUT));
}

// Once per rendered frame. `players` is a snapshot and is not modified.
// `vp` must be the same view-projection matrix the ESP is drawn with.
void aim_update(const std::vector<PlayerData>& players,
                const PlayerData& local,
                const CameraData& cam,
                const Matrix4x4& vp)
{
    (void)local; // weapon id needs an offset we don't have, so profiles stay default
    auto& cfg = Config::get().aim;
    auto& ov  = Overlay::get();

    auto drop_lock = [] {
        g_lock = {};
        g_human.reset_on_release();
    };

    if (!cfg.enabled)    { if (g_lock.locked_ptr) drop_lock(); return; }
    if (!cam.is_valid)   { if (g_lock.locked_ptr) drop_lock(); return; }
    if (!ov.is_active()) { if (g_lock.locked_ptr) drop_lock(); return; }

    if (!aim_key_down(cfg.hold_key)) {
        // Let the lock linger a few frames so tapping the key doesn't re-acquire
        // from scratch (and re-fire the overshoot) every time.
        if (g_lock.locked_ptr && ++g_lock.lost_frames > 5) drop_lock();
        return;
    }

    float sw = (float)ov.width();
    float sh = (float)ov.height();
    if (sw < 1.f || sh < 1.f) return;

    float dt = get_frame_dt_s();
    const WeaponProfile& prof = get_weapon_profile(-1);

    float fov_px = aim_fov_to_px(cfg.fov * prof.fov_scale, sh);
    if (fov_px < 1.f) return; // camera_fov misconfigured — don't guess

    const PlayerData* target = select_target(players, cam, vp, cfg, fov_px, sw, sh);
    if (!target) return;

    float dist_m = (target->position - cam.position).length();
    Vec3  aim_w  = select_aim_bone(*target, dist_m);

    Vec2 raw_delta;
    if (!target_screen_delta(vp, aim_w, sw, sh, raw_delta)) return;

    float remaining = std::sqrt(raw_delta.x * raw_delta.x + raw_delta.y * raw_delta.y);

    // Teleporting entity or a bad read: don't throw the mouse across the desk.
    if (remaining > std::sqrt(sw*sw + sh*sh) * 3.f) return;

    // Already on target — nothing to do, and crucially nothing to emit.
    constexpr float DEADZONE_PX = 1.2f; // [UNCALIBRATED]
    if (remaining < DEADZONE_PX) return;

    // Move a fraction of what's left each frame. dt*60/smooth keeps the feel the
    // same whether the overlay is running at 60 or 200 fps.
    float smooth = std::max(1.f, cfg.smoothing) * std::max(0.01f, prof.smooth_scale);
    float lerp_k = dt * 60.f / smooth;
    if (lerp_k > 1.f) lerp_k = 1.f;

    Vec2 move = { raw_delta.x * lerp_k, raw_delta.y * lerp_k };
    move = apply_humanization(move, remaining, cfg, prof, dt);

    g_human.acc_x += move.x;
    g_human.acc_y += move.y;

    // Clamp the vector, not each axis, so the direction survives the clamp.
    // This is the server-facing knob: if aim gets corrected, lower it.
    float eff_max = std::max(1.f, cfg.max_move_px * prof.max_move_scale);
    float acc_mag = std::sqrt(g_human.acc_x * g_human.acc_x + g_human.acc_y * g_human.acc_y);
    if (acc_mag > eff_max) {
        float k = eff_max / acc_mag;
        g_human.acc_x *= k;
        g_human.acc_y *= k;
    }

    // floor, not truncate: truncation rounds toward zero, so a steady -0.6/frame
    // drift never emits anything while +0.6 eventually does. floor keeps the
    // remainder in [0,1) and treats both directions the same.
    float fx = std::floor(g_human.acc_x);
    float fy = std::floor(g_human.acc_y);
    int idx = (int)fx;
    int idy = (int)fy;
    g_human.acc_x -= fx;
    g_human.acc_y -= fy;

    if (idx == 0 && idy == 0) return;

    // Re-check both gates: the user may have let go or alt-tabbed since the top
    // of this function, and the whole point is never to move their mouse then.
    if (!aim_key_down(cfg.hold_key)) return;
    if (!ov.is_active())            return;

    send_mouse_move(idx, idy);
}

// MOUSEEVENTF_MOVE has no held state, so there's nothing to release — this just
// clears our own state. Kept for shutdown and in case button events ever get added.
void aim_release_held() {
    g_lock = {};
    g_human.reset_on_release();
}
