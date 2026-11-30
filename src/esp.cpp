#include "entity_reader.h"
#include "config.h"
#include "gaster_math.h"
#include "overlay.h"
#include <imgui.h>
#include <cstdio>
#include <cmath>

// EAC vector: read-only RPM — no game writes here.

// ── Draw helpers ─────────────────────────────────────────────────────────────
static ImU32 to_imcol(const ColourRGBA& c) {
    return IM_COL32((int)(c.r*255), (int)(c.g*255), (int)(c.b*255), (int)(c.a*255));
}

static void draw_box(ImDrawList* dl, Vec2 screen, float h, ImU32 col, float thickness = 1.5f) {
    float w = h * 0.4f; // aspect ratio for character box
    ImVec2 tl = {screen.x - w, screen.y - h};
    ImVec2 br = {screen.x + w, screen.y};
    dl->AddRect(tl, br, col, 0.f, 0, thickness);
}

static void draw_snapline(ImDrawList* dl, Vec2 screen, int sw, int sh, ImU32 col) {
    dl->AddLine({(float)(sw/2), (float)sh}, {screen.x, screen.y}, col, 1.0f);
}

// Approximate skeleton: 7 bones for a standing character.
// Positions derived from head (top of box) to feet (bottom of box).
// Since we only have world position + height, we approximate screen bone positions.
static void draw_skeleton(ImDrawList* dl, Vec2 head_s, Vec2 feet_s, ImU32 col) {
    if (!head_s.x && !head_s.y) return;
    float dx = head_s.x - feet_s.x;
    float dy = head_s.y - feet_s.y;
    float h  = std::sqrt(dx*dx + dy*dy);
    if (h < 4.f) return;

    // Spine
    ImVec2 head   = {head_s.x, head_s.y};
    ImVec2 neck   = {head_s.x + dx*0.1f, head_s.y + dy*0.1f};
    ImVec2 chest  = {head_s.x + dx*0.3f, head_s.y + dy*0.3f};
    ImVec2 pelvis = {head_s.x + dx*0.55f, head_s.y + dy*0.55f};
    ImVec2 feet   = {feet_s.x, feet_s.y};

    float arm_w = h * 0.18f;
    ImVec2 lshoulder = {chest.x - arm_w, chest.y};
    ImVec2 rshoulder = {chest.x + arm_w, chest.y};
    ImVec2 lhand     = {chest.x - arm_w*1.6f, chest.y + dy*0.2f};
    ImVec2 rhand     = {chest.x + arm_w*1.6f, chest.y + dy*0.2f};
    ImVec2 lknee     = {pelvis.x - arm_w*0.5f, pelvis.y + dy*0.2f};
    ImVec2 rknee     = {pelvis.x + arm_w*0.5f, pelvis.y + dy*0.2f};
    ImVec2 lfoot     = {feet.x - arm_w*0.4f, feet.y};
    ImVec2 rfoot     = {feet.x + arm_w*0.4f, feet.y};

    // Spine line
    dl->AddLine(head, neck,   col, 1.f);
    dl->AddLine(neck, chest,  col, 1.f);
    dl->AddLine(chest, pelvis,col, 1.f);
    // Legs
    dl->AddLine(pelvis, lknee, col, 1.f);
    dl->AddLine(lknee, lfoot,  col, 1.f);
    dl->AddLine(pelvis, rknee, col, 1.f);
    dl->AddLine(rknee, rfoot,  col, 1.f);
    // Arms
    dl->AddLine(lshoulder, chest,  col, 1.f);
    dl->AddLine(rshoulder, chest,  col, 1.f);
    dl->AddLine(lshoulder, lhand,  col, 1.f);
    dl->AddLine(rshoulder, rhand,  col, 1.f);
    // Head circle
    float r = h * 0.06f;
    dl->AddCircle(head, r < 2.f ? 2.f : r, col, 12, 1.f);
}

// ── Player ESP ────────────────────────────────────────────────────────────────
void esp_draw_players(const std::vector<PlayerData>& players,
                      const PlayerData& local,
                      const CameraData& /*cam*/,
                      const Matrix4x4& view_proj)
{
    auto& cfg = Config::get().esp;
    if (!cfg.enabled) return;

    auto& ov  = Overlay::get();
    int sw = ov.width(), sh = ov.height();
    auto* dl  = ImGui::GetBackgroundDrawList();

    for (const auto& p : players) {
        if (!p.is_valid) continue;

        float dist = (p.position - local.position).len();
        if (cfg.visibility_check && dist > cfg.max_distance) continue;

        // World-to-screen (head approx: +1.7m Y)
        Vec3 head_w = {p.position.x, p.position.y + 1.7f, p.position.z};
        Vec3 feet_w = p.position;
        Vec2 head_s, feet_s;
        if (!view_proj.world_to_screen(head_w, sw, sh, head_s)) continue;
        view_proj.world_to_screen(feet_w, sw, sh, feet_s);

        float box_h = std::abs(head_s.y - feet_s.y);
        if (box_h < 4.f) continue;

        ImU32 col = p.is_dead
            ? to_imcol(cfg.col_dead)
            : to_imcol(cfg.col_visible);

        if (cfg.box)
            draw_box(dl, {head_s.x, head_s.y + box_h * 0.5f}, box_h * 0.5f, col);

        if (cfg.skeleton)
            draw_skeleton(dl, head_s, feet_s, col);

        if (cfg.snapline)
            draw_snapline(dl, feet_s, sw, sh, col);

        // Name + distance label
        float label_x = head_s.x;
        float label_y = head_s.y - 2.f;
        char buf[64];
        if (cfg.name && cfg.distance)
            snprintf(buf, sizeof(buf), "[%d] %.0fm", p.entity_id, dist);
        else if (cfg.name)
            snprintf(buf, sizeof(buf), "[%d]", p.entity_id);
        else if (cfg.distance)
            snprintf(buf, sizeof(buf), "%.0fm", dist);
        else
            buf[0] = '\0';

        if (buf[0]) {
            ImVec2 ts = ImGui::CalcTextSize(buf);
            dl->AddText({label_x - ts.x*0.5f, label_y - ts.y}, IM_COL32_WHITE, buf);
        }

        // Armor indicator: small dot
        if (p.has_armor) {
            dl->AddCircleFilled({head_s.x + box_h*0.4f + 4.f, head_s.y - box_h*0.5f},
                                3.f, IM_COL32(0,180,255,220));
        }
    }
}

// ── Loot ESP ──────────────────────────────────────────────────────────────────
// EAC vector: read-only RPM — markers drawn from memory snapshot. No writes.
void esp_draw_loots(const std::vector<LootData>& loots,
                    const Matrix4x4& view_proj)
{
    auto& cfg = Config::get().loot_esp;
    if (!cfg.enabled) return;

    auto& ov = Overlay::get();
    int sw = ov.width(), sh = ov.height();
    auto* dl = ImGui::GetBackgroundDrawList();
    ImU32 col = IM_COL32(
        (int)(cfg.col_loot.r * 255),
        (int)(cfg.col_loot.g * 255),
        (int)(cfg.col_loot.b * 255),
        (int)(cfg.col_loot.a * 255));

    int drawn = 0;
    for (const auto& loot : loots) {
        if (!loot.is_valid) continue;
        if (loot.dist > cfg.max_distance) continue; // already sorted by dist
        if (drawn >= cfg.max_items) break;

        Vec2 screen;
        if (!view_proj.world_to_screen(loot.position, sw, sh, screen)) continue;

        // Diamond marker (4 lines around center)
        constexpr float R = 5.f;
        dl->AddLine({screen.x,     screen.y - R}, {screen.x + R, screen.y    }, col, 1.5f);
        dl->AddLine({screen.x + R, screen.y    }, {screen.x,     screen.y + R}, col, 1.5f);
        dl->AddLine({screen.x,     screen.y + R}, {screen.x - R, screen.y    }, col, 1.5f);
        dl->AddLine({screen.x - R, screen.y    }, {screen.x,     screen.y - R}, col, 1.5f);

        // Optional filled center dot
        if (cfg.show_dot)
            dl->AddCircleFilled({screen.x, screen.y}, 2.f, col);

        // Distance label below the diamond
        char buf[64];
        int boff = 0;
        if (cfg.show_dist)
            boff += snprintf(buf + boff, sizeof(buf) - boff, "%.0fm", loot.dist);
        if (cfg.show_id)
            boff += snprintf(buf + boff, sizeof(buf) - boff, " #%d", loot.id);

        if (boff > 0) {
            ImVec2 ts = ImGui::CalcTextSize(buf);
            dl->AddText({screen.x - ts.x * 0.5f, screen.y + R + 2.f},
                        col, buf);
        }

        ++drawn;
    }
}

// ── Vehicle ESP ───────────────────────────────────────────────────────────────
void esp_draw_vehicles(const std::vector<VehicleData>& vehicles,
                       const PlayerData& local,
                       const Matrix4x4& view_proj)
{
    auto& cfg = Config::get().vehicle_esp;
    if (!cfg.enabled) return;

    auto& ov = Overlay::get();
    int sw = ov.width(), sh = ov.height();
    auto* dl = ImGui::GetBackgroundDrawList();

    for (const auto& v : vehicles) {
        if (!v.is_valid) continue;
        float dist = (v.position - local.position).len();
        if (dist > cfg.max_distance) continue;

        // Vehicle is roughly 1.5m tall, 2m long — project roof and floor
        Vec3 roof_w  = {v.position.x, v.position.y + 1.5f, v.position.z};
        Vec3 floor_w = v.position;
        Vec2 roof_s, floor_s;
        if (!view_proj.world_to_screen(roof_w, sw, sh, roof_s)) continue;
        view_proj.world_to_screen(floor_w, sw, sh, floor_s);

        float h = std::abs(roof_s.y - floor_s.y);
        if (h < 3.f) continue;

        bool moving = std::abs(v.speed_kmh) > 2.f;
        ImU32 box_col = moving ? to_imcol(cfg.col_moving) : to_imcol(cfg.col_parked);

        if (cfg.box) {
            float w = h * 1.4f; // vehicles are wider than tall
            ImVec2 tl = {roof_s.x - w, roof_s.y};
            ImVec2 br = {roof_s.x + w, floor_s.y};
            dl->AddRect(tl, br, box_col, 0.f, 0, 1.5f);
        }

        // Heading indicator: line from center pointing in yaw direction
        if (cfg.heading_shade) {
            Vec3 fwd_w = {
                v.position.x + std::sinf(v.yaw * 3.14159f/180.f) * 3.f,
                v.position.y + 0.5f,
                v.position.z + std::cosf(v.yaw * 3.14159f/180.f) * 3.f
            };
            Vec2 fwd_s;
            if (view_proj.world_to_screen(fwd_w, sw, sh, fwd_s)) {
                dl->AddLine({roof_s.x, (roof_s.y + floor_s.y)*0.5f},
                            {fwd_s.x, fwd_s.y},
                            box_col, 2.f);
            }
        }

        // Tracer from bottom of screen to vehicle center
        if (cfg.tracer) {
            dl->AddLine({(float)(sw/2), (float)sh},
                        {floor_s.x, floor_s.y}, box_col, 1.f);
        }

        // Label
        char buf[128];
        int  off = 0;
        if (cfg.speed)
            off += snprintf(buf+off, sizeof(buf)-off, "%.0f km/h ", v.speed_kmh);
        if (cfg.engine_state)
            off += snprintf(buf+off, sizeof(buf)-off, v.engine_on ? "[ON]" : "[OFF]");
        off += snprintf(buf+off, sizeof(buf)-off, " %.0fm", dist);

        if (off > 0) {
            ImVec2 ts = ImGui::CalcTextSize(buf);
            dl->AddText({roof_s.x - ts.x*0.5f, roof_s.y - ts.y - 2.f},
                        IM_COL32_WHITE, buf);
        }
    }
}
