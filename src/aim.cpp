// aim.cpp — Gaster_rr aimbot
// Catalog: 2026.11.23.11.50.55
//
// EAC VECTOR TABLE:
//   - Handle rights used:  PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ  (read-only)
//   - WriteProcessMemory:  NEVER
//   - SendInput:           MOUSEEVENTF_MOVE only — no button events
//   - Thread creation:     NONE in game process
//   - Page writes:         NONE
//   - Module visibility:   Not modified
//   - EAC read surface:    0 (pure external read + SendInput)
//
// SERVER-SIDE VECTOR TABLE (per feature):
//   - Aim angle jump per tick:  visible — controlled by MAX_MOVE_PX [UNCALIBRATED]
//   - Input rate:               1 SendInput per rendered frame (~60/s) — humanize with sub-frame jitter
//   - Speed clamp tolerance:    unknown — tune MAX_MOVE_PX downward until no rubber-band
//   - Aim angle jump per tick:  clamped to MAX_MOVE_PX pixels/frame; actual degrees depend on FOV [UNCALIBRATED]
//   - GetNetworkPing mismatch:  not exposed here — no position writes
//
// All timing, magnitude, FOV values are [UNCALIBRATED].
// Tune every labeled value in-game vs. server rubber-band response before shipping.
//
// DESIGN OVERVIEW:
//   1. Target selection — closest to crosshair inside FOV cone, with hysteresis lock
//      (locked target stays preferred until it dies, leaves FOV, or better target is
//       much closer to screen center to avoid jittery lock switching)
//   2. Multi-bone aim — head when far, chest when close, interpolated in between
//   3. Accumulator-based smoothing — sub-pixel fractional moves are carried between frames
//      and not lost to integer truncation
//   4. Multi-strate humanization:
//      a. Sinusoidal micro-tremor (low-freq, simulates breath hold)
//      b. High-freq noise layer (simulates finger jitter)
//      c. Overshoot + correction (a human slightly overshoots and corrects)
//      d. Magnitude-aware: jitter scales with move magnitude so near-zero moves are still noisy
//   5. Per-weapon profile stubs — extend WeaponProfile table with real weapon IDs from dump
//   6. Proper VP W2S is used in main.cpp; aim delta uses tangent-angle math in cam-space
//      (does NOT require VP matrix — it derives its own angular offset from quaternion)
//   7. Focus check: overlay or game window must be foreground; activation key re-checked
//      immediately before every SendInput emit
//   8. All held-key safety: no button-down events, so aim_release_held() is a no-op but kept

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
#include <chrono>

// ── Constants ─────────────────────────────────────────────────────────────────
static constexpr float PI      = 3.14159265f;
static constexpr float DEG2RAD = PI / 180.f;
static constexpr float RAD2DEG = 180.f / PI;

// ── Uncalibrated tuning knobs ─────────────────────────────────────────────────
// CAMERA_FOV_DEG: Unity camera vertical FOV in degrees.
// If wrong, FOV cone in degrees and pixel-delta scale will both be off.
// How to calibrate: aim at a wall corner 50m away; note pixel offset from center;
// compute tan(offset_px / half_screen_h) * RAD2DEG * 2 = FOV.
static constexpr float CAMERA_FOV_DEG = 60.f; // [UNCALIBRATED]

// MAX_MOVE_PX: hard cap on SendInput delta per frame (pixels).
// Protects against server-visible angle jumps. Lower = safer = slower.
// If the server corrects your aim position, lower this.
static constexpr float MAX_MOVE_PX = 18.f; // [UNCALIBRATED]

// HEAD_HEIGHT_M: Y offset above player origin to reach head center.
static constexpr float HEAD_HEIGHT_M  = 1.72f; // [UNCALIBRATED]
// CHEST_HEIGHT_M: Y offset for chest aim point.
static constexpr float CHEST_HEIGHT_M = 1.25f; // [UNCALIBRATED]
// PELVIS_HEIGHT_M: Y offset for pelvis aim point (spray tracking).
static constexpr float PELVIS_HEIGHT_M = 0.80f; // [UNCALIBRATED]

// BONE_TRANSITION_NEAR / FAR: distance range (metres) over which bone selection
// transitions from head (far) to chest (close). Outside this range, single bone.
static constexpr float BONE_TRANSITION_NEAR = 15.f;  // [UNCALIBRATED] — chest at <15m
static constexpr float BONE_TRANSITION_FAR  = 60.f;  // [UNCALIBRATED] — head at >60m

// TARGET_LOCK_HYSTERESIS: a locked target's screen-dist is multiplied by this before
// comparing to a challenger. Prevents jittery switching to a marginally better target.
static constexpr float TARGET_LOCK_HYSTERESIS = 0.6f;

// TARGET_LOCK_MAX_FRAMES: unlock after this many frames if locked target invalid/dead.
static constexpr int TARGET_LOCK_MAX_FRAMES = 90; // ~1.5 s at 60 fps

// ── Per-weapon profile ────────────────────────────────────────────────────────
// Add real weapon entity IDs from Il2CppDumper WeaponModel TypeDef.
// All values [UNCALIBRATED] — tune per weapon recoil pattern.
struct WeaponProfile {
    int32_t weapon_id;    // entity ID; -1 = default fallback
    float   fov_scale;    // multiplier on cfg.fov for this weapon
    float   smooth_scale; // multiplier on cfg.smoothing
    float   jitter_x;     // override jitter X (if > 0, else use cfg value)
    float   jitter_y;     // override jitter Y (if > 0, else use cfg value)
    float   max_move_scale; // multiplier on MAX_MOVE_PX
};

// Extend this table with real weapon IDs from the dump.
// weapon_id=-1 is the default profile used when no match is found.
static const WeaponProfile WEAPON_PROFILES[] = {
    // { weapon_id,  fov_scale, smooth_scale, jitter_x, jitter_y, max_move_scale }
    { -1,  1.0f,  1.0f,  0.f, 0.f, 1.0f }, // default [UNCALIBRATED]
    // Examples — populate with real IDs from dump:
    // { 101, 1.2f,  1.1f,  0.f, 0.f, 0.9f }, // Assault rifle
    // { 205, 0.8f,  1.3f,  0.f, 0.f, 0.7f }, // Sniper rifle
    // { 312, 1.5f,  0.9f,  0.f, 0.f, 1.2f }, // SMG
};
static constexpr int WEAPON_PROFILE_COUNT =
    (int)(sizeof(WEAPON_PROFILES) / sizeof(WEAPON_PROFILES[0]));

static const WeaponProfile& get_weapon_profile(int32_t weapon_id) {
    for (int i = 0; i < WEAPON_PROFILE_COUNT; ++i)
        if (WEAPON_PROFILES[i].weapon_id == weapon_id)
            return WEAPON_PROFILES[i];
    return WEAPON_PROFILES[0]; // default (weapon_id == -1)
}

// ── Frame timer ───────────────────────────────────────────────────────────────
// Used to scale timing-dependent effects independently of frame rate.
static float get_frame_dt_s() {
    static ULONGLONG last_tick = GetTickCount64();
    ULONGLONG now = GetTickCount64();
    float dt = (float)(now - last_tick) * 0.001f;
    last_tick = now;
    if (dt < 0.0001f) dt = 0.0001f;
    if (dt > 0.1f)    dt = 0.1f; // clamp spikes (menu open, lag)
    return dt;
}

// ── High-resolution monotonic timer (for humanization phases) ────────────────
static double get_time_s() {
    static LARGE_INTEGER freq = {};
    static LARGE_INTEGER t0   = {};
    static bool init = false;
    if (!init) {
        QueryPerformanceFrequency(&freq);
        QueryPerformanceCounter(&t0);
        init = true;
    }
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return (double)(now.QuadPart - t0.QuadPart) / (double)freq.QuadPart;
}

// ── Humanization state ────────────────────────────────────────────────────────
struct HumanState {
    // Layer 1: low-frequency breath tremor (sinusoidal, slow)
    double breath_phase_x = 0.0;
    double breath_phase_y = 0.3; // start offset so X/Y don't sync

    // Layer 2: high-frequency finger noise (pseudo-random walk)
    float noise_x = 0.f;
    float noise_y = 0.f;

    // Layer 3: overshoot accumulator
    // When we first acquire a target, we briefly overshoot then correct.
    // magnitude: how many extra pixels we're currently overshooting.
    float overshoot_x = 0.f;
    float overshoot_y = 0.f;
    bool  overshoot_armed = false; // true when target just acquired

    // Sub-pixel accumulator: fractional pixels carried between frames.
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

// ── Target lock state ─────────────────────────────────────────────────────────
struct LockState {
    uintptr_t locked_ptr     = 0;    // server_model ptr of locked target
    int32_t   locked_entity  = -1;
    int       lock_frames    = 0;    // frames since lock acquired
    int       lost_frames    = 0;    // consecutive frames the locked target was not found valid
};

// ── Module-level persistent state ────────────────────────────────────────────
static HumanState g_human{};
static LockState  g_lock{};

// ── Pseudo-random noise ───────────────────────────────────────────────────────
// LCG-based, tiny and inline — good enough for per-frame noise.
static uint32_t g_rng_state = 0x13371337u;
static float rng_f11() { // returns [-1, 1]
    g_rng_state = g_rng_state * 1664525u + 1013904223u;
    uint32_t v = (g_rng_state >> 9) | 0x3F800000u; // float in [1,2)
    float f;
    memcpy(&f, &v, sizeof(f));
    return (f - 1.5f) * 2.f; // remap [1,2) → [-1, 1]
}

// ── Bone selection ────────────────────────────────────────────────────────────
// Returns aim world position based on distance: head far, chest close.
// Bone heights are [UNCALIBRATED].
static Vec3 select_aim_bone(const PlayerData& p, float dist_m) {
    float t = (dist_m - BONE_TRANSITION_NEAR) / (BONE_TRANSITION_FAR - BONE_TRANSITION_NEAR);
    t = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
    float h = CHEST_HEIGHT_M + t * (HEAD_HEIGHT_M - CHEST_HEIGHT_M);
    return { p.position.x, p.position.y + h, p.position.z };
}

// ── FOV pixel radius ─────────────────────────────────────────────────────────
// Convert aim FOV (degrees) to pixel radius at screen height sh.
// Requires knowing CAMERA_FOV_DEG [UNCALIBRATED].
static float fov_to_px(float fov_deg, int sh) {
    // Screen half-height subtends CAMERA_FOV_DEG/2 degrees.
    // Pixel per radian = sh / (2 * tan(CAMERA_FOV_DEG/2 * DEG2RAD))
    // fov_px = fov_deg/CAMERA_FOV_DEG * sh (approximation linear in degrees, good <30deg)
    // More accurate: use tan ratio:
    float tan_aim  = std::tanf(fov_deg * DEG2RAD * 0.5f);
    float tan_cam  = std::tanf(CAMERA_FOV_DEG * DEG2RAD * 0.5f);
    return tan_aim / tan_cam * (float)sh * 0.5f;
}

// ── Cam-space aim delta ───────────────────────────────────────────────────────
// Returns (dx, dy) in screen pixels required to point at aim_world.
// Uses tangent-angle projection — does NOT need VP matrix.
// Unity camera: left-handed, Y-up, forward = +Z in view space.
// Quaternion convention: Unity stores camera rotation as world→local.
// Inverse quaternion (negate xyz) rotates world vectors into view space.
//
// [UNCALIBRATED] relies on CAMERA_FOV_DEG being correct.
static Vec2 aim_delta_px(const Vec3& aim_world, const Vec3& cam_pos, const Quat& cam_rot,
                          int /*sw*/, int sh)
{
    Vec3 dir = {
        aim_world.x - cam_pos.x,
        aim_world.y - cam_pos.y,
        aim_world.z - cam_pos.z
    };
    float dist = dir.length();
    if (dist < 0.01f) return {};

    // Rotate dir into view space via inverse quaternion
    Quat qi = { -cam_rot.x, -cam_rot.y, -cam_rot.z, cam_rot.w };
    Vec3 local = qi.rotate(dir);

    // local.z = forward (should be > 0 for targets in front)
    if (local.z <= 0.001f) return {};

    // Tangent angles
    float tx = local.x / local.z;
    float ty = local.y / local.z;

    // Pixel scale: half_height / tan(half_vfov)
    float half_h   = (float)sh * 0.5f;
    float scale_y  = half_h / std::tanf(CAMERA_FOV_DEG * DEG2RAD * 0.5f);
    float scale_x  = scale_y; // square pixels

    // -ty: Unity Y-up → screen Y-down
    return { tx * scale_x, -ty * scale_y };
}

// ── FOV test (pixel-space) ────────────────────────────────────────────────────
static bool in_fov_px(const Vec2& delta, float fov_px) {
    return (delta.x * delta.x + delta.y * delta.y) <= (fov_px * fov_px);
}

// ── Target selection ──────────────────────────────────────────────────────────
// Selects best target considering FOV cone + hysteresis lock.
// Returns pointer to selected PlayerData, or nullptr if none.
// Also updates g_lock state.
static const PlayerData* select_target(
    const std::vector<PlayerData>& players,
    const CameraData& cam,
    float fov_px,
    int sw, int sh)
{
    // Validate current lock
    bool lock_valid = false;
    const PlayerData* locked_p = nullptr;
    if (g_lock.locked_ptr != 0) {
        for (const auto& p : players) {
            if (!p.is_valid || p.is_dead) continue;
            if (p.server_model == g_lock.locked_ptr) {
                float dist_m = (p.position - cam.position).length();
                Vec3  bone   = select_aim_bone(p, dist_m);
                Vec2  delta  = aim_delta_px(bone, cam.position, cam.rotation, sw, sh);
                if (in_fov_px(delta, fov_px * (1.f / TARGET_LOCK_HYSTERESIS))) {
                    locked_p  = &p;
                    lock_valid = true;
                }
                break;
            }
        }
    }

    // Find best challenger (closest to screen center inside FOV)
    float best_d2   = std::numeric_limits<float>::max();
    const PlayerData* best_p = nullptr;

    for (const auto& p : players) {
        if (!p.is_valid || p.is_dead) continue;

        float dist_m = (p.position - cam.position).length();
        Vec3  bone   = select_aim_bone(p, dist_m);
        Vec2  delta  = aim_delta_px(bone, cam.position, cam.rotation, sw, sh);
        if (!in_fov_px(delta, fov_px)) continue;

        float d2 = delta.x * delta.x + delta.y * delta.y;

        // If we have a valid lock, the challenger must be significantly better
        // (factor TARGET_LOCK_HYSTERESIS) to override
        float effective_d2 = (lock_valid && locked_p && p.server_model != g_lock.locked_ptr)
                             ? d2 / (TARGET_LOCK_HYSTERESIS * TARGET_LOCK_HYSTERESIS)
                             : d2;

        if (effective_d2 < best_d2) {
            best_d2 = effective_d2;
            best_p  = &p;
        }
    }

    // Handle lock transitions
    if (best_p) {
        bool switching = (best_p->server_model != g_lock.locked_ptr);
        if (switching) {
            // New target — reset human state so overshoot arms
            g_human.reset_on_acquire();
            g_lock.locked_ptr    = best_p->server_model;
            g_lock.locked_entity = best_p->entity_id;
            g_lock.lock_frames   = 0;
            g_lock.lost_frames   = 0;
        } else {
            g_lock.lock_frames++;
            g_lock.lost_frames = 0;
        }
    } else {
        // No target in FOV
        g_lock.lost_frames++;
        if (g_lock.lost_frames > TARGET_LOCK_MAX_FRAMES) {
            g_lock.locked_ptr    = 0;
            g_lock.locked_entity = -1;
            g_lock.lock_frames   = 0;
            g_lock.lost_frames   = 0;
            g_human.reset_on_release();
        }
    }

    return best_p;
}

// ── Humanization ─────────────────────────────────────────────────────────────
// Three-layer noise applied to raw move delta.
// All magnitudes [UNCALIBRATED] — start conservative, reduce if detected.
//
// SERVER-SIDE NOTE: even humanized aim is visible as a consistent angle trend
// toward target. The jitter layers create plausible variance but cannot hide
// the statistical trend. Only reducing overall aim accuracy (miss on purpose)
// would fully mask it, at the cost of functionality.
static Vec2 apply_humanization(Vec2 raw, const AimConfig& cfg,
                                const WeaponProfile& prof, float dt)
{
    double t = get_time_s();
    float mag = std::sqrtf(raw.x * raw.x + raw.y * raw.y);

    // ── Layer 1: Breath tremor (sinusoidal, low frequency ~0.3 Hz) ─────────
    // Phase advances by time, not by frame, so it's frame-rate independent.
    g_human.breath_phase_x += dt * 0.28 * PI; // ~0.14 Hz in X [UNCALIBRATED]
    g_human.breath_phase_y += dt * 0.31 * PI; // ~0.155 Hz in Y (slightly off X) [UNCALIBRATED]

    float jx = (cfg.jitter_x > 0.f ? cfg.jitter_x : 0.3f);
    float jy = (cfg.jitter_y > 0.f ? cfg.jitter_y : 0.2f);
    if (prof.jitter_x > 0.f) jx = prof.jitter_x;
    if (prof.jitter_y > 0.f) jy = prof.jitter_y;

    float breath_x = jx * (float)std::sin(g_human.breath_phase_x);
    float breath_y = jy * (float)std::cos(g_human.breath_phase_y);

    // ── Layer 2: High-frequency finger noise (random walk, clamped) ────────
    // Magnitude scales with current move size: near-static aim has less noise.
    float noise_scale = 0.15f + 0.08f * (mag / (MAX_MOVE_PX + 0.001f)); // [UNCALIBRATED]
    g_human.noise_x += rng_f11() * jx * noise_scale;
    g_human.noise_y += rng_f11() * jy * noise_scale;
    // Decay toward zero (mean reversion), so noise doesn't drift unboundedly
    g_human.noise_x *= 0.70f; // [UNCALIBRATED] decay factor
    g_human.noise_y *= 0.70f;

    // ── Layer 3: Overshoot on target acquisition ────────────────────────────
    // When target is first acquired, generate a small overshoot that decays.
    if (g_human.overshoot_armed && mag > 0.5f) {
        // Overshoot: 15–30% of initial move in the target direction [UNCALIBRATED]
        float overshoot_frac = 0.20f + rng_f11() * 0.07f;
        g_human.overshoot_x  = raw.x * overshoot_frac;
        g_human.overshoot_y  = raw.y * overshoot_frac;
        g_human.overshoot_armed = false;
    }
    // Decay overshoot correction back toward zero (auto-corrects over ~15 frames)
    g_human.overshoot_x *= 0.87f; // [UNCALIBRATED]
    g_human.overshoot_y *= 0.87f;

    return {
        raw.x + breath_x + g_human.noise_x + g_human.overshoot_x,
        raw.y + breath_y + g_human.noise_y + g_human.overshoot_y
    };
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

// ── Main aim update ───────────────────────────────────────────────────────────
// Called every rendered frame from main.cpp.
// Players must be a snapshot from EntityReader — not modified here.
//
// EAC SURFACE: none in process (read-only). Input surface only via SendInput.
// Server surface: aim angle delta per network tick — clamped via MAX_MOVE_PX.
void aim_update(const std::vector<PlayerData>& players,
                const PlayerData& local,
                const CameraData& cam)
{
    (void)local; // weapon_id defaulted to -1 until weapon slot offset is confirmed from dump
    auto& cfg = Config::get().aim;
    auto& ov  = Overlay::get();

    // ── Feature gate ─────────────────────────────────────────────────────────
    if (!cfg.enabled) {
        // If disabled mid-lock, clean up human state
        if (g_lock.locked_ptr) {
            g_lock = {};
            g_human.reset_on_release();
        }
        return;
    }

    // ── Focus gate: overlay or game must be foreground ────────────────────────
    // is_active() returns true if overlay hwnd OR game hwnd is foreground,
    // OR if no game window is found at all (allow when standalone).
    if (!ov.is_active()) return;

    // ── Camera validity ───────────────────────────────────────────────────────
    if (!cam.is_valid) return;

    // ── Activation key: check immediately — re-checked again before emit ─────
    bool key_down = (GetAsyncKeyState(cfg.hold_key) & 0x8000) != 0;
    if (!key_down) {
        // Key released — decay lock and human state
        if (g_lock.locked_ptr) {
            g_lock.lost_frames++;
            if (g_lock.lost_frames > 5) {
                g_lock = {};
                g_human.reset_on_release();
            }
        }
        return;
    }

    // ── Screen size ───────────────────────────────────────────────────────────
    int sw = ov.width();
    int sh = ov.height();
    if (sw <= 0 || sh <= 0) return;

    // ── Frame delta time ──────────────────────────────────────────────────────
    float dt = get_frame_dt_s();

    // ── Weapon profile lookup ─────────────────────────────────────────────────
    // local.entity_id is the local player's entity ID, not weapon ID.
    // TODO: read weapon ID from local player's equipped weapon field (needs offset from dump).
    // For now, always default profile.
    int32_t weapon_id = -1; // [TODO: read from local player weapon slot]
    const WeaponProfile& prof = get_weapon_profile(weapon_id);

    // ── FOV in pixels ─────────────────────────────────────────────────────────
    float eff_fov  = cfg.fov * prof.fov_scale;
    float fov_px   = fov_to_px(eff_fov, sh);

    // ── Target selection with hysteresis lock ─────────────────────────────────
    const PlayerData* target = select_target(players, cam, fov_px, sw, sh);
    if (!target) return;

    // ── Aim bone position ────────────────────────────────────────────────────
    float dist_m = (target->position - cam.position).length();
    Vec3  aim_w  = select_aim_bone(*target, dist_m);

    // ── Raw pixel delta from camera-space tangent angles ────────────────────
    Vec2 raw_delta = aim_delta_px(aim_w, cam.position, cam.rotation, sw, sh);

    // Sanity: if delta is insanely large (entity teleporting, bad read),
    // reject to avoid massive mouse jump — 3x screen diagonal max
    float max_sane = std::sqrtf((float)(sw*sw + sh*sh)) * 3.f;
    if (raw_delta.x * raw_delta.x + raw_delta.y * raw_delta.y > max_sane * max_sane) return;

    // ── Smoothing with accumulator ────────────────────────────────────────────
    // Fraction-of-delta approach: move (1/smooth) of remaining delta per frame.
    // Accumulator carries sub-pixel remainder so they're not lost to truncation.
    // smooth=1 → instant snap (no smoothing)
    // smooth=12 → ~12 frames to reach target (at 60fps ≈ 0.2 s)
    // [UNCALIBRATED] — start high (slow), reduce until response feels right.
    float smooth = (cfg.smoothing < 1.f ? 1.f : cfg.smoothing) * prof.smooth_scale;
    // Frame-rate independent smoothing: fraction = 1 - exp(-dt * rate)
    // rate = ln(smooth) / smooth gives roughly the same feel as the fixed 1/smooth at 60fps
    // Simple approximation: lerp factor = dt * 60 / smooth
    float lerp_k = dt * 60.f / smooth;
    if (lerp_k > 1.f) lerp_k = 1.f;

    // Desired move this frame = raw_delta * lerp_k
    Vec2 move = { raw_delta.x * lerp_k, raw_delta.y * lerp_k };

    // ── Humanization (applied before accumulator, so noise is per-frame) ─────
    move = apply_humanization(move, cfg, prof, dt);

    // ── Accumulator: add this frame's desired move + carry fractional remainder
    g_human.acc_x += move.x;
    g_human.acc_y += move.y;

    // ── Hard clamp per frame (server-side anti-cheat protection) ─────────────
    // MAX_MOVE_PX is the most important server-safety parameter [UNCALIBRATED].
    // The clamp is applied to the accumulated value, not per-axis independently,
    // so it preserves angle direction.
    float eff_max = MAX_MOVE_PX * prof.max_move_scale;
    float acc_mag = std::sqrtf(g_human.acc_x * g_human.acc_x + g_human.acc_y * g_human.acc_y);
    if (acc_mag > eff_max) {
        float scale = eff_max / acc_mag;
        g_human.acc_x *= scale;
        g_human.acc_y *= scale;
    }

    // ── Integer truncation with sub-pixel accumulator ────────────────────────
    // Extract integer pixel counts, leave fractional remainder in accumulator.
    int idx = (int)g_human.acc_x;
    int idy = (int)g_human.acc_y;
    g_human.acc_x -= (float)idx;
    g_human.acc_y -= (float)idy;

    // Skip if zero (saves a SendInput syscall, which shows up in input rate monitoring)
    if (idx == 0 && idy == 0) return;

    // ── Re-check activation key immediately before emitting ──────────────────
    // Guard against the user releasing the key between the top check and here.
    if (!(GetAsyncKeyState(cfg.hold_key) & 0x8000)) return;

    // ── Re-check focus immediately before emitting ────────────────────────────
    if (!ov.is_active()) return;

    // ── Emit ──────────────────────────────────────────────────────────────────
    send_mouse_move(idx, idy);
}

// ── Key release safety ────────────────────────────────────────────────────────
// Called on shutdown or focus loss.
// MOUSEEVENTF_MOVE has no "held" state — no release needed.
// If MOUSEEVENTF_LEFTDOWN is ever added, add release here.
void aim_release_held() {
    g_lock = {};
    g_human.reset_on_release();
}
