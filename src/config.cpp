#include "config.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <cmath>

using json = nlohmann::json;

// ── RGBA helpers ─────────────────────────────────────────────────────────────
static void from_json(const json& j, ColourRGBA& c) {
    if (j.is_array() && j.size() == 4) {
        c.r = j[0]; c.g = j[1]; c.b = j[2]; c.a = j[3];
    }
}

// ── safe_get: ignore missing keys ────────────────────────────────────────────
template<typename T>
static void safe_get(const json& j, const char* key, T& out) {
    if (j.contains(key)) {
        try { j.at(key).get_to(out); } catch (...) {}
    }
}
static void safe_get_colour(const json& j, const char* key, ColourRGBA& out) {
    if (j.contains(key)) {
        try { from_json(j.at(key), out); } catch (...) {}
    }
}

// ── Load ─────────────────────────────────────────────────────────────────────
bool Config::load(const std::string& path) {
    std::ifstream f(path);
    if (!f.is_open()) return false;
    json j;
    try { f >> j; } catch (...) { return false; }

    safe_get(j, "profile_name", profile_name);

    if (j.contains("esp")) {
        auto& e = j["esp"];
        safe_get(e, "enabled",           esp.enabled);
        safe_get(e, "box",               esp.box);
        safe_get(e, "box_corner_style",  esp.box_corner_style);
        safe_get(e, "box_fill",          esp.box_fill);
        safe_get(e, "box_thickness",     esp.box_thickness);
        safe_get(e, "corner_len_frac",   esp.corner_len_frac);
        safe_get(e, "skeleton",          esp.skeleton);
        safe_get(e, "name",              esp.name);
        safe_get(e, "distance",          esp.distance);
        safe_get(e, "snapline",          esp.snapline);
        safe_get(e, "health_bar",        esp.health_bar);
        safe_get(e, "armor_bar",         esp.armor_bar);
        safe_get(e, "in_vehicle_icon",   esp.in_vehicle_icon);
        safe_get(e, "show_dead",         esp.show_dead);
        safe_get(e, "aim_fov_circle",    esp.aim_fov_circle);
        safe_get(e, "visibility_check",  esp.visibility_check);
        safe_get(e, "max_distance",      esp.max_distance);
        safe_get_colour(e, "col_visible",    esp.col_visible);
        safe_get_colour(e, "col_invisible",  esp.col_invisible);
        safe_get_colour(e, "col_dead",       esp.col_dead);
        safe_get_colour(e, "col_in_vehicle", esp.col_in_vehicle);
        safe_get_colour(e, "col_skeleton",   esp.col_skeleton);
        safe_get_colour(e, "col_snapline",   esp.col_snapline);
        safe_get_colour(e, "col_fov_circle", esp.col_fov_circle);
    }

    if (j.contains("vehicle_esp")) {
        auto& v = j["vehicle_esp"];
        safe_get(v, "enabled",          vehicle_esp.enabled);
        safe_get(v, "box",              vehicle_esp.box);
        safe_get(v, "box_corner_style", vehicle_esp.box_corner_style);
        safe_get(v, "box_thickness",    vehicle_esp.box_thickness);
        safe_get(v, "corner_len_frac",  vehicle_esp.corner_len_frac);
        safe_get(v, "heading_arrow",    vehicle_esp.heading_arrow);
        safe_get(v, "tracer",           vehicle_esp.tracer);
        safe_get(v, "speed",            vehicle_esp.speed);
        safe_get(v, "engine_state",     vehicle_esp.engine_state);
        safe_get(v, "driver_name",      vehicle_esp.driver_name);
        safe_get(v, "show_distance",    vehicle_esp.show_distance);
        safe_get(v, "max_distance",     vehicle_esp.max_distance);
        safe_get_colour(v, "col_moving", vehicle_esp.col_moving);
        safe_get_colour(v, "col_parked", vehicle_esp.col_parked);
        safe_get_colour(v, "col_arrow",  vehicle_esp.col_arrow);
    }

    if (j.contains("loot_esp")) {
        auto& l = j["loot_esp"];
        safe_get(l, "enabled",      loot_esp.enabled);
        safe_get(l, "show_id",      loot_esp.show_id);
        safe_get(l, "show_dist",    loot_esp.show_dist);
        safe_get(l, "show_dot",     loot_esp.show_dot);
        safe_get(l, "max_distance", loot_esp.max_distance);
        safe_get(l, "max_items",    loot_esp.max_items);
        safe_get_colour(l, "col_loot", loot_esp.col_loot);
    }

    if (j.contains("aim")) {
        auto& a = j["aim"];
        safe_get(a, "enabled",      aim.enabled);
        safe_get(a, "hold_key",     aim.hold_key);
        safe_get(a, "fov",          aim.fov);
        safe_get(a, "smoothing",    aim.smoothing);
        safe_get(a, "jitter_x",     aim.jitter_x);
        safe_get(a, "jitter_y",     aim.jitter_y);
        safe_get(a, "max_distance", aim.max_distance);
        safe_get(a, "max_move_px",  aim.max_move_px);
        safe_get(a, "target_dead",  aim.target_dead);
        safe_get(a, "vis_check",    aim.vis_check);
    }

    if (j.contains("view")) {
        auto& v = j["view"];
        safe_get(v, "camera_fov",          view.camera_fov);
        safe_get(v, "near_z",              view.near_z);
        safe_get(v, "far_z",               view.far_z);
        safe_get(v, "invert_camera_quat",  view.invert_camera_quat);
    }

    if (j.contains("radar")) {
        auto& r = j["radar"];
        safe_get(r, "enabled",       radar.enabled);
        safe_get(r, "range",         radar.range);
        safe_get(r, "size",          radar.size);
        safe_get(r, "pos_x",         radar.pos_x);
        safe_get(r, "pos_y",         radar.pos_y);
        safe_get(r, "show_players",  radar.show_players);
        safe_get(r, "show_vehicles", radar.show_vehicles);
        safe_get_colour(r, "col_player",  radar.col_player);
        safe_get_colour(r, "col_vehicle", radar.col_vehicle);
        safe_get_colour(r, "col_self",    radar.col_self);
    }

    if (j.contains("overlay")) {
        auto& o = j["overlay"];
        safe_get(o, "stream_proof", overlay.stream_proof);
        safe_get(o, "font_scale",   overlay.font_scale);
        safe_get(o, "hotkey_menu",  overlay.hotkey_menu);
    }

    sanitize();
    return true;
}

// A hand-edited or half-written config must not be able to put the tool in a
// state where it divides by zero, draws nothing, or sends a 4000 px mouse jump.
// Everything that reaches a divisor, a loop bound or SendInput gets clamped here.
void Config::sanitize() {
    auto clampf = [](float& v, float lo, float hi, float fallback) {
        if (!std::isfinite(v)) { v = fallback; return; }
        if (v < lo) v = lo;
        if (v > hi) v = hi;
    };
    auto clamp_col = [&](ColourRGBA& c) {
        clampf(c.r, 0.f, 1.f, 1.f); clampf(c.g, 0.f, 1.f, 1.f);
        clampf(c.b, 0.f, 1.f, 1.f); clampf(c.a, 0.f, 1.f, 1.f);
    };

    clampf(view.camera_fov, 20.f,  150.f,  60.f);
    clampf(view.near_z,     0.01f, 10.f,   0.3f);
    clampf(view.far_z,      50.f,  100000.f, 2000.f);
    if (view.far_z <= view.near_z) { view.near_z = 0.3f; view.far_z = 2000.f; }

    clampf(esp.box_thickness,   0.5f, 8.f,  1.5f);
    clampf(esp.corner_len_frac, 0.05f, 0.5f, 0.25f);
    clampf(esp.max_distance,    1.f,  5000.f, 300.f);
    clamp_col(esp.col_visible);   clamp_col(esp.col_invisible);
    clamp_col(esp.col_dead);      clamp_col(esp.col_in_vehicle);
    clamp_col(esp.col_skeleton);  clamp_col(esp.col_snapline);
    clamp_col(esp.col_fov_circle);

    clampf(vehicle_esp.box_thickness,   0.5f, 8.f,  1.5f);
    clampf(vehicle_esp.corner_len_frac, 0.05f, 0.5f, 0.20f);
    clampf(vehicle_esp.max_distance,    1.f,  5000.f, 400.f);
    clamp_col(vehicle_esp.col_moving); clamp_col(vehicle_esp.col_parked);
    clamp_col(vehicle_esp.col_arrow);

    clampf(loot_esp.max_distance, 1.f, 5000.f, 150.f);
    if (loot_esp.max_items < 1)    loot_esp.max_items = 1;
    if (loot_esp.max_items > 512)  loot_esp.max_items = 512;
    clamp_col(loot_esp.col_loot);

    clampf(aim.fov,          0.5f, 90.f,   8.f);
    clampf(aim.smoothing,    1.f,  200.f,  12.f);
    clampf(aim.jitter_x,     0.f,  10.f,   0.3f);
    clampf(aim.jitter_y,     0.f,  10.f,   0.2f);
    clampf(aim.max_distance, 1.f,  5000.f, 300.f);
    clampf(aim.max_move_px,  1.f,  200.f,  18.f);
    if (aim.hold_key <= 0 || aim.hold_key > 0xFE) aim.hold_key = VK_RBUTTON;

    // range is a divisor in the radar projection
    clampf(radar.range, 10.f,  5000.f, 200.f);
    clampf(radar.size,  60.f,  1200.f, 200.f);
    clampf(radar.pos_x, 0.f,   20000.f, 20.f);
    clampf(radar.pos_y, 0.f,   20000.f, 20.f);
    clamp_col(radar.col_player); clamp_col(radar.col_vehicle); clamp_col(radar.col_self);

    clampf(overlay.font_scale, 0.5f, 3.f, 1.f);
    if (overlay.hotkey_menu <= 0 || overlay.hotkey_menu > 0xFE)
        overlay.hotkey_menu = VK_INSERT;
}

// ── Save ─────────────────────────────────────────────────────────────────────
bool Config::save(const std::string& path) const {
    json j;
    j["profile_name"] = profile_name;

    j["esp"] = {
        {"enabled",           esp.enabled},
        {"box",               esp.box},
        {"box_corner_style",  esp.box_corner_style},
        {"box_fill",          esp.box_fill},
        {"box_thickness",     esp.box_thickness},
        {"corner_len_frac",   esp.corner_len_frac},
        {"skeleton",          esp.skeleton},
        {"name",              esp.name},
        {"distance",          esp.distance},
        {"snapline",          esp.snapline},
        {"health_bar",        esp.health_bar},
        {"armor_bar",         esp.armor_bar},
        {"in_vehicle_icon",   esp.in_vehicle_icon},
        {"show_dead",         esp.show_dead},
        {"aim_fov_circle",    esp.aim_fov_circle},
        {"visibility_check",  esp.visibility_check},
        {"max_distance",      esp.max_distance},
        {"col_visible",       json::array({esp.col_visible.r,    esp.col_visible.g,    esp.col_visible.b,    esp.col_visible.a})},
        {"col_invisible",     json::array({esp.col_invisible.r,  esp.col_invisible.g,  esp.col_invisible.b,  esp.col_invisible.a})},
        {"col_dead",          json::array({esp.col_dead.r,       esp.col_dead.g,       esp.col_dead.b,       esp.col_dead.a})},
        {"col_in_vehicle",    json::array({esp.col_in_vehicle.r, esp.col_in_vehicle.g, esp.col_in_vehicle.b, esp.col_in_vehicle.a})},
        {"col_skeleton",      json::array({esp.col_skeleton.r,   esp.col_skeleton.g,   esp.col_skeleton.b,   esp.col_skeleton.a})},
        {"col_snapline",      json::array({esp.col_snapline.r,   esp.col_snapline.g,   esp.col_snapline.b,   esp.col_snapline.a})},
        {"col_fov_circle",    json::array({esp.col_fov_circle.r, esp.col_fov_circle.g, esp.col_fov_circle.b, esp.col_fov_circle.a})},
    };

    j["vehicle_esp"] = {
        {"enabled",          vehicle_esp.enabled},
        {"box",              vehicle_esp.box},
        {"box_corner_style", vehicle_esp.box_corner_style},
        {"box_thickness",    vehicle_esp.box_thickness},
        {"corner_len_frac",  vehicle_esp.corner_len_frac},
        {"heading_arrow",    vehicle_esp.heading_arrow},
        {"tracer",           vehicle_esp.tracer},
        {"speed",            vehicle_esp.speed},
        {"engine_state",     vehicle_esp.engine_state},
        {"driver_name",      vehicle_esp.driver_name},
        {"show_distance",    vehicle_esp.show_distance},
        {"max_distance",     vehicle_esp.max_distance},
        {"col_moving",       json::array({vehicle_esp.col_moving.r, vehicle_esp.col_moving.g, vehicle_esp.col_moving.b, vehicle_esp.col_moving.a})},
        {"col_parked",       json::array({vehicle_esp.col_parked.r, vehicle_esp.col_parked.g, vehicle_esp.col_parked.b, vehicle_esp.col_parked.a})},
        {"col_arrow",        json::array({vehicle_esp.col_arrow.r,  vehicle_esp.col_arrow.g,  vehicle_esp.col_arrow.b,  vehicle_esp.col_arrow.a})},
    };

    j["loot_esp"] = {
        {"enabled",      loot_esp.enabled},
        {"show_id",      loot_esp.show_id},
        {"show_dist",    loot_esp.show_dist},
        {"show_dot",     loot_esp.show_dot},
        {"max_distance", loot_esp.max_distance},
        {"max_items",    loot_esp.max_items},
        {"col_loot",     json::array({loot_esp.col_loot.r, loot_esp.col_loot.g, loot_esp.col_loot.b, loot_esp.col_loot.a})},
    };

    j["aim"] = {
        {"enabled",      aim.enabled},
        {"hold_key",     aim.hold_key},
        {"fov",          aim.fov},
        {"smoothing",    aim.smoothing},
        {"jitter_x",     aim.jitter_x},
        {"jitter_y",     aim.jitter_y},
        {"max_distance", aim.max_distance},
        {"max_move_px",  aim.max_move_px},
        {"target_dead",  aim.target_dead},
        {"vis_check",    aim.vis_check},
    };

    j["view"] = {
        {"camera_fov",         view.camera_fov},
        {"near_z",             view.near_z},
        {"far_z",              view.far_z},
        {"invert_camera_quat", view.invert_camera_quat},
    };

    j["radar"] = {
        {"enabled",       radar.enabled},
        {"range",         radar.range},
        {"size",          radar.size},
        {"pos_x",         radar.pos_x},
        {"pos_y",         radar.pos_y},
        {"show_players",  radar.show_players},
        {"show_vehicles", radar.show_vehicles},
        {"col_player",    json::array({radar.col_player.r, radar.col_player.g, radar.col_player.b, radar.col_player.a})},
        {"col_vehicle",   json::array({radar.col_vehicle.r, radar.col_vehicle.g, radar.col_vehicle.b, radar.col_vehicle.a})},
        {"col_self",      json::array({radar.col_self.r, radar.col_self.g, radar.col_self.b, radar.col_self.a})},
    };

    j["overlay"] = {
        {"stream_proof", overlay.stream_proof},
        {"font_scale",   overlay.font_scale},
        {"hotkey_menu",  overlay.hotkey_menu},
    };

    std::ofstream f(path);
    if (!f.is_open()) return false;
    f << j.dump(4);
    return true;
}

Config& Config::get() {
    static Config inst;
    return inst;
}
