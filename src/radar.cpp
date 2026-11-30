#include "entity_reader.h"
#include "config.h"
#include "gaster_math.h"
#include "overlay.h"
#include <imgui.h>
#include <cmath>

// EAC vector: read-only RPM — no game writes.

static constexpr float PI = 3.14159265f;

static ImU32 to_imcol(const ColourRGBA& c) {
    auto ch = [](float v) -> int {
        int i = (int)(v * 255.f + 0.5f);
        return i < 0 ? 0 : (i > 255 ? 255 : i);
    };
    return IM_COL32(ch(c.r), ch(c.g), ch(c.b), ch(c.a));
}

void radar_draw(const std::vector<PlayerData>& players,
                const std::vector<VehicleData>& vehicles,
                const PlayerData& local,
                const CameraData& cam)
{
    auto& cfg = Config::get().radar;
    if (!cfg.enabled) return;

    // Everything here is positioned relative to the local player. Without a
    // valid one the blips would all be plotted from world origin, which puts
    // them nowhere near the right place — better to draw nothing.
    if (!local.is_valid || !cam.is_valid) return;
    if (cfg.range < 1.f || cfg.size < 1.f) return; // range is a divisor below

    auto* dl   = ImGui::GetBackgroundDrawList();
    float size = cfg.size;
    float cx   = cfg.pos_x + size * 0.5f;
    float cy   = cfg.pos_y + size * 0.5f;
    float r    = size * 0.5f;

    // Background
    dl->AddCircleFilled({cx, cy}, r, IM_COL32(0,0,0,160));
    dl->AddCircle({cx, cy}, r, IM_COL32(80,80,80,200), 64, 1.5f);

    // Distance rings
    for (float ring = 0.25f; ring < 1.0f; ring += 0.25f) {
        dl->AddCircle({cx, cy}, r * ring, IM_COL32(60,60,60,120), 32, 0.8f);
    }

    // Camera yaw for rotation (align radar to camera forward)
    // Extract yaw from camera quaternion
    float cam_yaw = 0.f;
    {
        Quat q = cam.rotation;
        float siny = 2.f*(q.w*q.y + q.x*q.z);
        float cosy = 1.f - 2.f*(q.y*q.y + q.z*q.z);
        cam_yaw = std::atan2(siny, cosy); // radians, Y-axis
    }

    // Helper: world offset → radar pixel
    auto world_to_radar = [&](Vec3 wpos) -> ImVec2 {
        float dx = wpos.x - local.position.x;
        float dz = wpos.z - local.position.z;
        // Rotate by negative cam yaw so forward is up on radar
        float cos_y = std::cos(-cam_yaw);
        float sin_y = std::sin(-cam_yaw);
        float rx = dx * cos_y - dz * sin_y;
        float rz = dx * sin_y + dz * cos_y;
        // Scale to radar pixels
        float scale = r / cfg.range;
        return {cx + rx * scale, cy - rz * scale}; // -Z because radar Y = world Z forward
    };

    // Players
    if (cfg.show_players) {
        for (const auto& p : players) {
            if (!p.is_valid || p.is_dead) continue;
            float dist = (p.position - local.position).len();
            if (dist > cfg.range) continue;
            ImVec2 rp = world_to_radar(p.position);
            // Clip to circle
            float dx = rp.x - cx, dy = rp.y - cy;
            if (dx*dx + dy*dy > r*r) continue;
            dl->AddCircleFilled(rp, 3.f, to_imcol(cfg.col_player));
        }
    }

    // Vehicles
    if (cfg.show_vehicles) {
        for (const auto& v : vehicles) {
            if (!v.is_valid) continue;
            float dist = (v.position - local.position).len();
            if (dist > cfg.range) continue;
            ImVec2 rp = world_to_radar(v.position);
            float dx = rp.x - cx, dy = rp.y - cy;
            if (dx*dx + dy*dy > r*r) continue;
            // Square for vehicles
            dl->AddRectFilled({rp.x-3.f, rp.y-3.f}, {rp.x+3.f, rp.y+3.f},
                              to_imcol(cfg.col_vehicle));
        }
    }

    // Self — always at center, triangle pointing up (camera forward)
    {
        ImVec2 p0 = {cx,       cy - 6.f};
        ImVec2 p1 = {cx - 4.f, cy + 4.f};
        ImVec2 p2 = {cx + 4.f, cy + 4.f};
        dl->AddTriangleFilled(p0, p1, p2, to_imcol(cfg.col_self));
    }
}
