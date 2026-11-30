#pragma once
#include <Windows.h>   // VK_INSERT and other VK_* constants
#include <string>
#include <cstdint>
#include <array>

// All colours as RGBA float[4] for ImGui compatibility.
// All numeric tuning values are labeled [UNCALIBRATED] — set in-game before shipping.

struct ColourRGBA { float r=1,g=1,b=1,a=1; };

struct EspConfig {
    bool enabled       = true;
    bool box           = true;
    bool skeleton      = true;
    bool name          = true;
    bool distance      = true;
    bool snapline      = false;
    bool visibility_check = true; // skip drawing dead or out-of-range
    float max_distance = 300.f;   // metres [UNCALIBRATED]
    ColourRGBA col_visible   = {0.f,  1.f,  0.f,  1.f}; // green
    ColourRGBA col_invisible = {1.f,  0.f,  0.f,  1.f}; // red
    ColourRGBA col_dead      = {0.5f, 0.5f, 0.5f, 0.6f};
};

struct VehicleEspConfig {
    bool enabled       = true;
    bool box           = true;
    bool heading_shade = true;
    bool tracer        = false;
    bool speed         = true;
    bool engine_state  = true;
    bool driver_name   = true;
    float max_distance = 400.f; // metres [UNCALIBRATED]
    ColourRGBA col_moving = {1.f, 0.8f, 0.f, 1.f}; // yellow
    ColourRGBA col_parked = {0.6f,0.6f,1.f, 0.8f}; // light blue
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
    bool    enabled     = true;
    int     hold_key    = 0x05;  // VK_XBUTTON1 (mouse side button)
    float   fov         = 8.f;   // degrees [UNCALIBRATED]
    float   smoothing   = 12.f;  // higher = slower [UNCALIBRATED]
    float   jitter_x    = 0.3f;  // px [UNCALIBRATED]
    float   jitter_y    = 0.2f;  // px [UNCALIBRATED]
    bool    vis_check   = true;
    // per-weapon profiles are handled in-code (profile index matched by entity weapon id)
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
    bool stream_proof  = true;
    float font_scale   = 1.0f;
    bool show_fps      = false;
    int  hotkey_menu   = VK_INSERT;
};

struct Config {
    EspConfig        esp;
    VehicleEspConfig vehicle_esp;
    LootEspConfig    loot_esp;
    AimConfig        aim;
    RadarConfig      radar;
    OverlayConfig    overlay;

    std::string profile_name = "default";

    bool load(const std::string& path);
    bool save(const std::string& path) const;

    static Config& get();
};
