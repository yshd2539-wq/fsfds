#pragma once
#include <Windows.h>   // VK_INSERT and other VK_* constants
#include <string>
#include <cstdint>
#include <array>

// All colours as RGBA float[4] for ImGui compatibility.
// All numeric tuning values are labeled [UNCALIBRATED] — set in-game before shipping.

struct ColourRGBA { float r=1,g=1,b=1,a=1; };

struct EspConfig {
    bool enabled          = true;

    // Box style
    bool box              = true;
    bool box_corner_style = true;  // true = corner-box, false = full rect
    bool box_fill         = false; // translucent fill inside box
    float box_thickness   = 1.5f; // outline thickness [px]
    float corner_len_frac = 0.25f; // corner length as fraction of box side

    // Info overlays
    bool skeleton         = true;
    bool name             = true;
    bool distance         = true;
    bool snapline         = false;
    bool health_bar       = true;  // vertical bar left of box (stub — needs health field)
    bool armor_bar        = true;  // vertical bar right of box
    bool in_vehicle_icon  = true;  // [V] tag when player is inside a vehicle
    bool show_dead        = true;  // draw dead players (greyed out)
    bool aim_fov_circle   = true;  // draw aimbot FOV circle on screen

    // Filter
    bool  visibility_check = true; // skip players beyond max_distance
    float max_distance     = 300.f; // metres [UNCALIBRATED]

    // Colors
    ColourRGBA col_visible   = {0.00f, 1.00f, 0.40f, 1.f}; // green
    ColourRGBA col_invisible = {1.00f, 0.30f, 0.10f, 1.f}; // red-orange
    ColourRGBA col_dead      = {0.45f, 0.45f, 0.45f, 0.6f};
    ColourRGBA col_in_vehicle= {0.90f, 0.80f, 0.10f, 1.f}; // yellow
    ColourRGBA col_skeleton  = {1.00f, 1.00f, 1.00f, 0.6f};
    ColourRGBA col_snapline  = {1.00f, 1.00f, 1.00f, 0.4f};
    ColourRGBA col_fov_circle= {1.00f, 1.00f, 1.00f, 0.3f};
};

struct VehicleEspConfig {
    bool enabled          = true;

    // Box
    bool box              = true;
    bool box_corner_style = true;   // corner-box style (matches player ESP look)
    float box_thickness   = 1.5f;
    float corner_len_frac = 0.20f;

    // Info overlays
    bool heading_arrow    = true;   // arrow in yaw direction (replaces old heading_shade line)
    bool tracer           = false;  // snapline from screen bottom to vehicle center
    bool speed            = true;   // speed label
    bool engine_state     = true;   // [ON]/[OFF] engine state
    bool driver_name      = true;   // driver entity_id or placeholder
    bool damage_bar       = false;  // damage bar (stub — needs damage field)
    bool plate            = false;  // license plate stub (not in dump yet)
    bool show_distance    = true;

    float max_distance    = 400.f; // metres [UNCALIBRATED]

    // Colors
    ColourRGBA col_moving = {1.00f, 0.80f, 0.00f, 1.f}; // yellow
    ColourRGBA col_parked = {0.55f, 0.65f, 1.00f, 0.9f}; // blue
    ColourRGBA col_arrow  = {1.00f, 0.60f, 0.00f, 1.f};
};

// ── Loot ESP config ───────────────────────────────────────────────────────────
// EAC vector: read-only RPM — markers drawn from memory snapshot.
struct LootEspConfig {
    bool    enabled      = true;
    bool    show_id      = false;      // show LootModel id (debugging)
    bool    show_dist    = true;
    bool    show_dot     = true;       // filled circle marker
    float   max_distance = 150.f;     // metres [UNCALIBRATED — game drops vary]
    int     max_items    = 64;         // cap per frame to avoid spam
    ColourRGBA col_loot  = {1.f, 0.85f, 0.f, 1.f}; // gold
};

struct AimConfig {
    bool    enabled      = true;
    int     hold_key     = VK_RBUTTON; // M2
    float   fov          = 8.f;   // degrees [UNCALIBRATED]
    float   smoothing    = 12.f;  // higher = slower [UNCALIBRATED]
    float   jitter_x     = 0.3f;  // px [UNCALIBRATED]
    float   jitter_y     = 0.2f;  // px [UNCALIBRATED]
    float   max_distance = 300.f; // don't lock past this [UNCALIBRATED]
    float   max_move_px  = 18.f;  // per-frame cap; the server-safety knob [UNCALIBRATED]
    bool    target_dead  = false; // lock dead bodies too
    bool    vis_check    = true;
    // weapon profiles live in aim.cpp, matched on weapon id
};

struct RadarConfig {
    bool    enabled      = true;
    float   range        = 200.f;  // world metres shown [UNCALIBRATED]
    float   size         = 200.f;  // pixels [UNCALIBRATED]
    float   pos_x        = 20.f;
    float   pos_y        = 20.f;
    bool    show_players = true;
    bool    show_vehicles= true;
    ColourRGBA col_player  = {0.f,1.f,0.f,1.f};
    ColourRGBA col_vehicle = {1.f,1.f,0.f,0.8f};
    ColourRGBA col_self    = {0.f,0.8f,1.f,1.f};
};

struct OverlayConfig {
    bool  stream_proof = true;
    float font_scale   = 1.0f;
    int   hotkey_menu  = VK_INSERT;
};

// Projection. This used to be a literal 60.f copy-pasted into main.cpp, aim.cpp
// and esp.cpp, all three of which had to agree or the FOV circle would lie about
// where the aimbot actually locks. One value, tunable at runtime.
//
// Calibrating camera_fov: put the crosshair on something, strafe until it sits at
// the screen edge, and adjust until ESP boxes stay glued to players across the
// whole screen. Too low = boxes drift outward from centre, too high = inward.
struct ViewConfig {
    float camera_fov = 60.f; // vertical, degrees [UNCALIBRATED]
    float near_z     = 0.3f;
    float far_z      = 2000.f;

    // The maths assumes BattleCameraModel.Orientation is the camera's world
    // rotation. If it turns out to be stored pre-inverted, the whole ESP comes
    // out mirrored — tick this instead of waiting for a rebuild.
    bool invert_camera_quat = false;
};

struct Config {
    EspConfig        esp;
    VehicleEspConfig vehicle_esp;
    LootEspConfig    loot_esp;
    AimConfig        aim;
    RadarConfig      radar;
    OverlayConfig    overlay;
    ViewConfig       view;

    std::string profile_name = "default";

    bool load(const std::string& path);
    bool save(const std::string& path) const;

    // Clamps everything that feeds a divisor, a loop bound or SendInput.
    // Runs after load; call again if values are set programmatically.
    void sanitize();

    static Config& get();
};
