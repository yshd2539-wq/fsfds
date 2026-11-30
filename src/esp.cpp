// esp.cpp — Gaster_rr ESP rendering
// Catalog: 2026.11.23.11.50.55
//
// EAC VECTOR TABLE:
//   - Handle rights:   PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ  (read-only)
//   - WriteProcessMemory: NEVER
//   - Thread creation:    NONE in game process
//   - Overlay surface:    Own D3D11 swapchain, transparent layered window — not injected
//   - EAC read surface:   0 (pure ImGui draw calls on own overlay, no game hooks)
//
// All height/width constants labeled [UNCALIBRATED] — calibrate vs real model in-game.

#include "entity_reader.h"
#include "config.h"
#include "gaster_math.h"
#include "overlay.h"

#include <imgui.h>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <vector>

// ═══════════════════════════════════════════════════════════════════════════════
//  Utility
// ═══════════════════════════════════════════════════════════════════════════════

static inline ImU32 to_imcol(const ColourRGBA& c, float alpha_mul = 1.f) {
    return IM_COL32(
        (int)(c.r * 255),
        (int)(c.g * 255),
        (int)(c.b * 255),
        (int)(c.a * alpha_mul * 255));
}

// Clamp a screen Vec2 to a reasonable range (guard against NaN/inf from bad reads)
static inline bool screen_valid(Vec2 s, float sw, float sh) {
    return std::isfinite(s.x) && std::isfinite(s.y)
        && s.x > -4096.f && s.x < sw + 4096.f
        && s.y > -4096.f && s.y < sh + 4096.f;
}

// ═══════════════════════════════════════════════════════════════════════════════
//  Box drawing — corner-box and full-rect styles
// ═══════════════════════════════════════════════════════════════════════════════

// Corner box: draws only the four corner L-shapes of a rectangle.
// tl / br: top-left and bottom-right of the box.
// len_x / len_y: corner arm lengths in pixels.
// Looks cleaner than a full rect; classic ESP style.
static void draw_corner_box(ImDrawList* dl,
                             ImVec2 tl, ImVec2 br,
                             ImU32 col, float thickness,
                             float len_x, float len_y)
{
    // Top-left
    dl->AddLine({tl.x,          tl.y         }, {tl.x + len_x, tl.y         }, col, thickness);
    dl->AddLine({tl.x,          tl.y         }, {tl.x,         tl.y + len_y }, col, thickness);
    // Top-right
    dl->AddLine({br.x,          tl.y         }, {br.x - len_x, tl.y         }, col, thickness);
    dl->AddLine({br.x,          tl.y         }, {br.x,         tl.y + len_y }, col, thickness);
    // Bottom-left
    dl->AddLine({tl.x,          br.y         }, {tl.x + len_x, br.y         }, col, thickness);
    dl->AddLine({tl.x,          br.y         }, {tl.x,         br.y - len_y }, col, thickness);
    // Bottom-right
    dl->AddLine({br.x,          br.y         }, {br.x - len_x, br.y         }, col, thickness);
    dl->AddLine({br.x,          br.y         }, {br.x,         br.y - len_y }, col, thickness);
}

// Dispatches to corner-box or full-rect depending on config.
// box_cx: horizontal center of box. head_sy: top of box. feet_sy: bottom of box.
static void draw_player_box(ImDrawList* dl,
                             float box_cx, float head_sy, float feet_sy,
                             float box_w,
                             const EspConfig& cfg, ImU32 col)
{
    ImVec2 tl = { box_cx - box_w, head_sy };
    ImVec2 br = { box_cx + box_w, feet_sy };

    if (cfg.box_fill) {
        dl->AddRectFilled(tl, br, to_imcol({col == 0 ? 0.f : 0.f, 0.f, 0.f, 0.08f}));
        // translucent black fill regardless of colour — subtle depth cue
        dl->AddRectFilled(tl, br, (col & 0x00FFFFFF) | 0x14000000); // col at 8% alpha
    }

    float lx = (br.x - tl.x) * cfg.corner_len_frac;
    float ly = (br.y - tl.y) * cfg.corner_len_frac;

    if (cfg.box_corner_style)
        draw_corner_box(dl, tl, br, col, cfg.box_thickness, lx, ly);
    else
        dl->AddRect(tl, br, col, 0.f, 0, cfg.box_thickness);
}

// ═══════════════════════════════════════════════════════════════════════════════
//  Skeleton — 2D screen-space skeleton from two anchor points
// ═══════════════════════════════════════════════════════════════════════════════
// head_s = top of box, feet_s = bottom of box.
// All bone positions are approximated from these two anchors.
// No actual bone data from memory (would require more offsets from dump).
// [UNCALIBRATED] proportions — adjust if skeleton looks wrong in-game.
static void draw_skeleton(ImDrawList* dl, Vec2 head_s, Vec2 feet_s, ImU32 col)
{
    float h = std::abs(feet_s.y - head_s.y);
    if (h < 8.f) return; // too small to draw skeleton

    // Spine axis (may be tilted slightly for a moving character)
    float dx = feet_s.x - head_s.x;
    float dy = feet_s.y - head_s.y;

    // Bone positions (fractions along spine axis from head)
    auto bone = [&](float t) -> ImVec2 {
        return { head_s.x + dx * t, head_s.y + dy * t };
    };

    ImVec2 head_pt  = bone(0.00f);
    ImVec2 neck_pt  = bone(0.10f);
    ImVec2 chest_pt = bone(0.28f);
    ImVec2 belly_pt = bone(0.45f);
    ImVec2 hip_pt   = bone(0.55f);
    ImVec2 feet_pt  = { feet_s.x, feet_s.y };

    // Perpendicular arm/leg width based on box height
    float perp_x =  dy / h; // normalized perpendicular (screen-space)
    float perp_y = -dx / h;
    float arm_w  =  h * 0.20f; // [UNCALIBRATED]
    float leg_w  =  h * 0.12f; // [UNCALIBRATED]

    ImVec2 lshoulder = { chest_pt.x - perp_x * arm_w, chest_pt.y - perp_y * arm_w };
    ImVec2 rshoulder = { chest_pt.x + perp_x * arm_w, chest_pt.y + perp_y * arm_w };
    ImVec2 lhand     = { lshoulder.x + dx*0.18f - perp_x*arm_w*0.5f,
                         lshoulder.y + dy*0.18f - perp_y*arm_w*0.5f };
    ImVec2 rhand     = { rshoulder.x + dx*0.18f + perp_x*arm_w*0.5f,
                         rshoulder.y + dy*0.18f + perp_y*arm_w*0.5f };

    ImVec2 lknee  = { hip_pt.x - perp_x*leg_w + dx*0.22f,
                      hip_pt.y - perp_y*leg_w + dy*0.22f };
    ImVec2 rknee  = { hip_pt.x + perp_x*leg_w + dx*0.22f,
                      hip_pt.y + perp_y*leg_w + dy*0.22f };
    ImVec2 lfoot  = { feet_pt.x - perp_x*leg_w*0.6f,
                      feet_pt.y - perp_y*leg_w*0.6f };
    ImVec2 rfoot  = { feet_pt.x + perp_x*leg_w*0.6f,
                      feet_pt.y + perp_y*leg_w*0.6f };

    // Spine
    dl->AddLine(neck_pt,  chest_pt, col, 1.2f);
    dl->AddLine(chest_pt, belly_pt, col, 1.2f);
    dl->AddLine(belly_pt, hip_pt,   col, 1.2f);
    // Arms
    dl->AddLine(lshoulder, chest_pt, col, 1.2f);
    dl->AddLine(rshoulder, chest_pt, col, 1.2f);
    dl->AddLine(lshoulder, lhand,    col, 1.2f);
    dl->AddLine(rshoulder, rhand,    col, 1.2f);
    // Legs
    dl->AddLine(hip_pt, lknee,  col, 1.2f);
    dl->AddLine(hip_pt, rknee,  col, 1.2f);
    dl->AddLine(lknee,  lfoot,  col, 1.2f);
    dl->AddLine(rknee,  rfoot,  col, 1.2f);
    // Head circle
    float head_r = h * 0.07f;
    if (head_r < 2.f) head_r = 2.f;
    if (head_r > 12.f) head_r = 12.f;
    dl->AddCircle(head_pt, head_r, col, 12, 1.2f);
    // Neck connector
    dl->AddLine(head_pt, neck_pt, col, 1.2f);
}

// ═══════════════════════════════════════════════════════════════════════════════
//  Bars (health / armor)
// ═══════════════════════════════════════════════════════════════════════════════
// Drawn as thin vertical bars adjacent to the box.
// fraction in [0, 1]. fill_col / bg_col.
// STUB: health fraction is not available without a health field in PlayerData.
// The bar is drawn with fraction=1 until the offset is added to the dump.
static void draw_vertical_bar(ImDrawList* dl,
                               float x, float top_y, float bot_y,
                               float fraction,
                               ImU32 fill_col, ImU32 bg_col,
                               float bar_w = 3.f)
{
    float h = bot_y - top_y;
    if (h < 2.f) return;
    fraction = fraction < 0.f ? 0.f : (fraction > 1.f ? 1.f : fraction);

    // Background
    dl->AddRectFilled({ x, top_y }, { x + bar_w, bot_y }, bg_col);
    // Fill (from bottom up)
    float fill_h = h * fraction;
    dl->AddRectFilled({ x, top_y + h - fill_h }, { x + bar_w, bot_y }, fill_col);
    // Outline
    dl->AddRect({ x, top_y }, { x + bar_w, bot_y }, IM_COL32(0, 0, 0, 160), 0.f, 0, 1.f);
}

// ═══════════════════════════════════════════════════════════════════════════════
//  Arrow helper (vehicle heading)
// ═══════════════════════════════════════════════════════════════════════════════
// Draws a filled arrowhead from origin → tip, with given half-width.
static void draw_arrow(ImDrawList* dl,
                        ImVec2 origin, ImVec2 tip,
                        float half_width, ImU32 col)
{
    float dx = tip.x - origin.x;
    float dy = tip.y - origin.y;
    float len = std::sqrtf(dx*dx + dy*dy);
    if (len < 1.f) return;
    float nx = -dy / len, ny = dx / len; // perpendicular
    // Arrowhead triangle: tip + two base points
    ImVec2 base1 = { origin.x + nx * half_width, origin.y + ny * half_width };
    ImVec2 base2 = { origin.x - nx * half_width, origin.y - ny * half_width };
    dl->AddTriangleFilled(tip, base1, base2, col);
    // Stem line
    dl->AddLine(origin, tip, col, 1.5f);
}

// ═══════════════════════════════════════════════════════════════════════════════
//  FOV circle (aimbot visual)
// ═══════════════════════════════════════════════════════════════════════════════
// Drawn once, centered on crosshair. fov_px is the radius in screen pixels.
// [UNCALIBRATED] fov_px mirrors aim.cpp FOV calculation — must use same CAMERA_FOV_DEG.
static constexpr float FOV_CIRCLE_CAMERA_FOV_DEG = 60.f; // [UNCALIBRATED] — mirror aim.cpp

static void draw_fov_circle(ImDrawList* dl, float cx, float cy, float sh,
                             float aim_fov_deg, const EspConfig& cfg)
{
    if (!cfg.aim_fov_circle) return;
    // fov_px: same formula as aim.cpp fov_to_px()
    float tan_aim = std::tanf(aim_fov_deg * (3.14159265f / 180.f) * 0.5f);
    float tan_cam = std::tanf(FOV_CIRCLE_CAMERA_FOV_DEG * (3.14159265f / 180.f) * 0.5f);
    float fov_px  = tan_aim / tan_cam * sh * 0.5f;
    if (fov_px < 2.f || fov_px > sh * 2.f) return;

    ImU32 col = to_imcol(cfg.col_fov_circle);
    dl->AddCircle({ cx, cy }, fov_px, col, 64, 1.0f);
}

// ═══════════════════════════════════════════════════════════════════════════════
//  Player ESP
// ═══════════════════════════════════════════════════════════════════════════════
// EAC vector: read-only — all data from memory snapshot. No process writes.
//
// Player box coordinate system:
//   head_w: world position of top of head (player origin + HEAD_HEIGHT_M)
//   feet_w: world position of feet        (player origin)
//   box_w : half-width of bounding box in screen pixels (derived from box height)
//
// Color logic:
//   - in_vehicle && cfg.in_vehicle_icon → col_in_vehicle
//   - is_dead                           → col_dead (if cfg.show_dead)
//   - otherwise                         → col_visible  (we can't tell visibility
//                                          from outside without LOS ray — no writes)
//   NOTE: col_invisible would require a line-of-sight check that we cannot do
//   externally without a game write (e.g. physics query). Stub is left here;
//   it currently uses col_visible for all alive players. If a flag is later
//   derived from the game state (e.g. server-reported visibility), wire it here.
static constexpr float PLAYER_HEAD_HEIGHT_M  = 1.72f; // [UNCALIBRATED]
static constexpr float PLAYER_BOX_WIDTH_FRAC = 0.38f; // box half-width as frac of height [UNCALIBRATED]

void esp_draw_players(const std::vector<PlayerData>& players,
                      const PlayerData& local,
                      const CameraData& cam,
                      const Matrix4x4& view_proj)
{
    (void)cam; // LOS check requires write-access to process — EAC-unsafe; deferred
    auto& cfg = Config::get().esp;
    if (!cfg.enabled) return;

    auto& ov  = Overlay::get();
    float sw  = (float)ov.width();
    float sh  = (float)ov.height();
    auto* dl  = ImGui::GetBackgroundDrawList();

    // ── FOV circle (once, before player loop) ─────────────────────────────────
    draw_fov_circle(dl, sw * 0.5f, sh * 0.5f, sh,
                    Config::get().aim.fov, cfg);

    for (const auto& p : players) {
        if (!p.is_valid) continue;

        // Dead filter
        if (p.is_dead && !cfg.show_dead) continue;

        // Distance filter
        float dist = (p.position - local.position).length();
        if (cfg.visibility_check && dist > cfg.max_distance) continue;

        // ── World → screen ────────────────────────────────────────────────────
        Vec3 head_w = { p.position.x, p.position.y + PLAYER_HEAD_HEIGHT_M, p.position.z };
        Vec3 feet_w = p.position;

        Vec2 head_s, feet_s;
        bool head_ok = view_proj.world_to_screen(head_w, sw, sh, head_s);
        bool feet_ok = view_proj.world_to_screen(feet_w, sw, sh, feet_s);

        if (!head_ok && !feet_ok) continue; // both behind camera
        if (!head_ok) head_s = feet_s; // partial: use feet as fallback
        if (!feet_ok) feet_s = head_s;

        if (!screen_valid(head_s, sw, sh) || !screen_valid(feet_s, sw, sh)) continue;

        // Box dimensions
        float box_h = feet_s.y - head_s.y;
        if (box_h < 4.f) continue;   // too small
        float box_cx = head_s.x;     // horizontal center of player on screen
        float box_w  = box_h * PLAYER_BOX_WIDTH_FRAC;

        // ── Color selection ───────────────────────────────────────────────────
        ImU32 col;
        if (p.is_dead)
            col = to_imcol(cfg.col_dead);
        else if (p.in_vehicle)
            col = to_imcol(cfg.col_in_vehicle);
        else
            col = to_imcol(cfg.col_visible);
        // col_invisible: would need a server-visible or derived visibility flag.
        // Not wired — see note above.

        ImU32 skel_col = to_imcol(cfg.col_skeleton);

        // ── Bounding box ──────────────────────────────────────────────────────
        if (cfg.box)
            draw_player_box(dl, box_cx, head_s.y, feet_s.y, box_w, cfg, col);

        // ── Skeleton ──────────────────────────────────────────────────────────
        if (cfg.skeleton && !p.is_dead)
            draw_skeleton(dl, head_s, feet_s, skel_col);

        // ── Snapline from screen bottom-center to player feet ─────────────────
        if (cfg.snapline) {
            ImU32 snap_col = to_imcol(cfg.col_snapline);
            dl->AddLine({ sw * 0.5f, sh }, { feet_s.x, feet_s.y }, snap_col, 1.0f);
        }

        // ── Health bar (LEFT of box) ───────────────────────────────────────────
        // STUB: health fraction = 1.f until health offset is confirmed from dump.
        // Wire: replace 1.f with (p.health / p.max_health) when available.
        if (cfg.health_bar) {
            float hp_frac = 1.f; // [STUB — no health field in PlayerData yet]
            float bar_x   = box_cx - box_w - 5.f;
            draw_vertical_bar(dl, bar_x, head_s.y, feet_s.y, hp_frac,
                              IM_COL32(50, 230, 90, 220),  // green fill
                              IM_COL32(0,  0,   0,  160)); // dark bg
        }

        // ── Armor bar (RIGHT of box) ───────────────────────────────────────────
        // has_armor is bool — draw full bar if armored, empty if not.
        if (cfg.armor_bar) {
            float arm_frac = p.has_armor ? 1.f : 0.f;
            float bar_x    = box_cx + box_w + 2.f;
            draw_vertical_bar(dl, bar_x, head_s.y, feet_s.y, arm_frac,
                              IM_COL32(90, 160, 255, 220),  // blue fill
                              IM_COL32(0,  0,   0,  160));
        }

        // ── Labels (name, distance, in_vehicle tag) ────────────────────────────
        // Drawn above the box, centered horizontally.
        {
            char buf[128];
            int  boff = 0;

            // "Name": no name field in PlayerData — show entity_id as placeholder.
            // Wire: replace entity_id with p.name string when dump confirms offset.
            if (cfg.name)
                boff += snprintf(buf + boff, sizeof(buf) - boff, "[%d]", p.entity_id);

            if (cfg.distance) {
                if (boff > 0) buf[boff++] = ' ';
                boff += snprintf(buf + boff, sizeof(buf) - boff, "%.0fm", dist);
            }

            if (cfg.in_vehicle_icon && p.in_vehicle) {
                if (boff > 0) buf[boff++] = ' ';
                boff += snprintf(buf + boff, sizeof(buf) - boff, "[V]");
            }

            if (p.is_dead && boff > 0) {
                // append dead marker
                boff += snprintf(buf + boff, sizeof(buf) - boff, " [DEAD]");
            }

            if (boff > 0) {
                ImVec2 ts = ImGui::CalcTextSize(buf);
                // Shadow
                dl->AddText({ box_cx - ts.x * 0.5f + 1.f, head_s.y - ts.y - 1.f },
                             IM_COL32(0, 0, 0, 180), buf);
                // Text
                dl->AddText({ box_cx - ts.x * 0.5f, head_s.y - ts.y - 2.f },
                             col, buf);
            }
        }
    }
}

// ═══════════════════════════════════════════════════════════════════════════════
//  Vehicle ESP
// ═══════════════════════════════════════════════════════════════════════════════
// [UNCALIBRATED] vehicle dimensions — tune to actual car bounding boxes in-game.
static constexpr float VEH_HEIGHT_M = 1.6f; // [UNCALIBRATED]
static constexpr float VEH_WIDTH_FRAC = 1.6f; // box half-width as fraction of height [UNCALIBRATED]

void esp_draw_vehicles(const std::vector<VehicleData>& vehicles,
                       const PlayerData& local,
                       const Matrix4x4& view_proj)
{
    auto& cfg = Config::get().vehicle_esp;
    if (!cfg.enabled) return;

    auto& ov  = Overlay::get();
    float sw  = (float)ov.width();
    float sh  = (float)ov.height();
    auto* dl  = ImGui::GetBackgroundDrawList();

    for (const auto& v : vehicles) {
        if (!v.is_valid) continue;

        float dist = (v.position - local.position).length();
        if (dist > cfg.max_distance) continue;

        // ── World → screen ────────────────────────────────────────────────────
        Vec3 roof_w  = { v.position.x, v.position.y + VEH_HEIGHT_M, v.position.z };
        Vec3 floor_w = v.position;

        Vec2 roof_s, floor_s;
        bool roof_ok  = view_proj.world_to_screen(roof_w,  sw, sh, roof_s);
        bool floor_ok = view_proj.world_to_screen(floor_w, sw, sh, floor_s);

        if (!roof_ok && !floor_ok) continue;
        if (!roof_ok)  roof_s  = floor_s;
        if (!floor_ok) floor_s = roof_s;

        if (!screen_valid(roof_s, sw, sh) || !screen_valid(floor_s, sw, sh)) continue;

        float box_h = std::abs(floor_s.y - roof_s.y);
        if (box_h < 3.f) continue;

        float box_cx = roof_s.x;
        float box_w  = box_h * VEH_WIDTH_FRAC;

        bool  moving  = std::fabsf(v.speed_kmh) > 2.f;
        ImU32 box_col = moving ? to_imcol(cfg.col_moving) : to_imcol(cfg.col_parked);
        ImU32 arr_col = to_imcol(cfg.col_arrow);

        // ── Box ───────────────────────────────────────────────────────────────
        if (cfg.box) {
            ImVec2 tl = { box_cx - box_w, roof_s.y  };
            ImVec2 br = { box_cx + box_w, floor_s.y };

            float lx = (br.x - tl.x) * cfg.corner_len_frac;
            float ly = (br.y - tl.y) * cfg.corner_len_frac;

            if (cfg.box_corner_style)
                draw_corner_box(dl, tl, br, box_col, cfg.box_thickness, lx, ly);
            else
                dl->AddRect(tl, br, box_col, 0.f, 0, cfg.box_thickness);
        }

        // ── Heading arrow (yaw direction projected to screen) ─────────────────
        // Projects a world point 4m ahead in yaw direction to get screen arrow tip.
        // Unity yaw in degrees, +Y-up: forward = (sin(yaw°), 0, cos(yaw°)).
        // [UNCALIBRATED] yaw convention — verify in-game. ROB RUN uses Unity default.
        if (cfg.heading_arrow) {
            constexpr float ARROW_WORLD_LEN = 4.f; // [UNCALIBRATED] — metres ahead
            float yaw_rad = v.yaw * (3.14159265f / 180.f);
            Vec3 fwd_w = {
                v.position.x + std::sinf(yaw_rad) * ARROW_WORLD_LEN,
                v.position.y + VEH_HEIGHT_M * 0.5f,
                v.position.z + std::cosf(yaw_rad) * ARROW_WORLD_LEN
            };
            Vec3 orig_w = {
                v.position.x,
                v.position.y + VEH_HEIGHT_M * 0.5f,
                v.position.z
            };
            Vec2 fwd_s, orig_s;
            if (view_proj.world_to_screen(fwd_w,  sw, sh, fwd_s)  &&
                view_proj.world_to_screen(orig_w, sw, sh, orig_s) &&
                screen_valid(fwd_s, sw, sh) && screen_valid(orig_s, sw, sh))
            {
                // Arrow half-width scales with box size
                float hw = box_h * 0.10f;
                if (hw < 2.f) hw = 2.f;
                draw_arrow(dl,
                           { orig_s.x, orig_s.y },
                           { fwd_s.x,  fwd_s.y  },
                           hw, arr_col);
            }
        }

        // ── Tracer (snapline from screen bottom to vehicle center) ────────────
        if (cfg.tracer) {
            float center_y = (roof_s.y + floor_s.y) * 0.5f;
            dl->AddLine({ sw * 0.5f, sh },
                        { floor_s.x, center_y },
                        box_col, 1.0f);
        }

        // ── Labels ────────────────────────────────────────────────────────────
        {
            char buf[256];
            int  boff = 0;

            if (cfg.speed)
                boff += snprintf(buf+boff, sizeof(buf)-boff, "%.0f km/h", v.speed_kmh);

            if (cfg.engine_state) {
                if (boff > 0) buf[boff++] = ' ';
                boff += snprintf(buf+boff, sizeof(buf)-boff,
                                 v.engine_on ? "[ENG:ON]" : "[ENG:OFF]");
            }

            if (cfg.show_distance) {
                if (boff > 0) buf[boff++] = ' ';
                boff += snprintf(buf+boff, sizeof(buf)-boff, "%.0fm", dist);
            }

            // Driver: entity_id or placeholder
            if (cfg.driver_name) {
                if (boff > 0) { buf[boff++] = '\n'; }
                boff += snprintf(buf+boff, sizeof(buf)-boff, "driver:[stub]");
                // Wire: read driver entity_id from CarClientModel._driverId or similar
            }

            if (cfg.damage_bar) {
                // STUB — no damage field in VehicleData yet
                // Wire: draw_vertical_bar when damage offset confirmed from dump
            }

            if (boff > 0) {
                // Handle newline in label: split at '\n'
                // Simple approach: draw two lines
                char* nl = strchr(buf, '\n');
                float lbl_y = roof_s.y - 2.f;

                if (nl) {
                    *nl = '\0';
                    // Line 1
                    ImVec2 ts1 = ImGui::CalcTextSize(buf);
                    float y1 = lbl_y - ts1.y * 2.f - 2.f;
                    dl->AddText({ box_cx - ts1.x * 0.5f + 1.f, y1 + 1.f }, IM_COL32(0,0,0,180), buf);
                    dl->AddText({ box_cx - ts1.x * 0.5f,       y1       }, IM_COL32_WHITE, buf);
                    // Line 2
                    char* line2 = nl + 1;
                    ImVec2 ts2 = ImGui::CalcTextSize(line2);
                    float y2 = lbl_y - ts2.y - 2.f;
                    dl->AddText({ box_cx - ts2.x * 0.5f + 1.f, y2 + 1.f }, IM_COL32(0,0,0,180), line2);
                    dl->AddText({ box_cx - ts2.x * 0.5f,       y2       }, IM_COL32(180,180,180,255), line2);
                } else {
                    ImVec2 ts = ImGui::CalcTextSize(buf);
                    float y = lbl_y - ts.y - 2.f;
                    dl->AddText({ box_cx - ts.x * 0.5f + 1.f, y + 1.f }, IM_COL32(0,0,0,180), buf);
                    dl->AddText({ box_cx - ts.x * 0.5f,       y       }, IM_COL32_WHITE, buf);
                }
            }
        }
    }
}

// ═══════════════════════════════════════════════════════════════════════════════
//  Loot ESP
// ═══════════════════════════════════════════════════════════════════════════════
// EAC vector: read-only RPM — no process writes.
// Only active during battle (loot dict doesn't exist in freeroam).
// Loot is sorted by distance in entity_reader.cpp (closest first) before passing here.
//
// Visual: diamond marker at loot world position, with distance + optional ID label.
// [UNCALIBRATED] max_distance — tune to game drop-distance spread.
void esp_draw_loots(const std::vector<LootData>& loots,
                    const Matrix4x4& view_proj)
{
    auto& cfg = Config::get().loot_esp;
    if (!cfg.enabled) return;

    auto& ov  = Overlay::get();
    float sw  = (float)ov.width();
    float sh  = (float)ov.height();
    auto* dl  = ImGui::GetBackgroundDrawList();

    ImU32 col = to_imcol(cfg.col_loot);

    int drawn = 0;
    for (const auto& loot : loots) {
        if (!loot.is_valid) continue;
        if (loot.dist > cfg.max_distance) continue;
        if (drawn >= cfg.max_items) break;

        Vec2 screen;
        if (!view_proj.world_to_screen(loot.position, sw, sh, screen)) continue;
        if (!screen_valid(screen, sw, sh)) continue;

        // ── Diamond marker ────────────────────────────────────────────────────
        constexpr float R_OUTER = 6.f;
        constexpr float R_INNER = 2.5f;

        // Outer diamond
        dl->AddLine({ screen.x,         screen.y - R_OUTER }, { screen.x + R_OUTER, screen.y         }, col, 1.5f);
        dl->AddLine({ screen.x + R_OUTER, screen.y         }, { screen.x,         screen.y + R_OUTER }, col, 1.5f);
        dl->AddLine({ screen.x,         screen.y + R_OUTER }, { screen.x - R_OUTER, screen.y         }, col, 1.5f);
        dl->AddLine({ screen.x - R_OUTER, screen.y         }, { screen.x,         screen.y - R_OUTER }, col, 1.5f);

        // Center fill dot
        if (cfg.show_dot)
            dl->AddCircleFilled({ screen.x, screen.y }, R_INNER, col);

        // ── Label (below marker) ──────────────────────────────────────────────
        {
            char buf[64];
            int boff = 0;

            if (cfg.show_dist)
                boff += snprintf(buf+boff, sizeof(buf)-boff, "%.0fm", loot.dist);

            if (cfg.show_id) {
                if (boff > 0) buf[boff++] = ' ';
                boff += snprintf(buf+boff, sizeof(buf)-boff, "#%d", loot.id);
            }

            if (boff > 0) {
                ImVec2 ts = ImGui::CalcTextSize(buf);
                // Shadow + text
                dl->AddText({ screen.x - ts.x * 0.5f + 1.f, screen.y + R_OUTER + 3.f },
                             IM_COL32(0, 0, 0, 180), buf);
                dl->AddText({ screen.x - ts.x * 0.5f,       screen.y + R_OUTER + 2.f },
                             col, buf);
            }
        }

        ++drawn;
    }
}
