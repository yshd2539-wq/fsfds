// ESP drawing. Catalog 2026.11.23.11.50.55
//
// EAC surface: none. Reads come in as a snapshot from entity_reader; this file
// only issues ImGui draw calls on our own swapchain. No writes, no injection,
// no hooks in the game process.
//
// Model dimensions below are all guesses until measured in-game.

#include "entity_reader.h"
#include "config.h"
#include "gaster_math.h"
#include "overlay.h"

#include <imgui.h>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <vector>

// ═══════════════════════════════════════════════════════════════════════════════
//  Utility
// ═══════════════════════════════════════════════════════════════════════════════

// Clamped: a hand-edited config with a component > 1 would otherwise wrap round
// inside IM_COL32 and come out as a different colour entirely.
static inline ImU32 to_imcol(const ColourRGBA& c, float alpha_mul = 1.f) {
    auto ch = [](float v) -> int {
        int i = (int)(v * 255.f + 0.5f);
        return i < 0 ? 0 : (i > 255 ? 255 : i);
    };
    return IM_COL32(ch(c.r), ch(c.g), ch(c.b), ch(c.a * alpha_mul));
}

// NaN/inf from a bad read, or coordinates so far off-screen that ImGui would
// chew through them for nothing.
static inline bool screen_valid(Vec2 s, float sw, float sh) {
    return std::isfinite(s.x) && std::isfinite(s.y)
        && s.x > -4096.f && s.x < sw + 4096.f
        && s.y > -4096.f && s.y < sh + 4096.f;
}

// ── Label builder ─────────────────────────────────────────────────────────────
// The old pattern was:
//     if (off > 0) buf[off++] = ' ';
//     off += snprintf(buf + off, sizeof(buf) - off, ...);
// snprintf returns what it *would* have written, so on truncation off runs past
// the buffer, `sizeof(buf) - off` underflows to a huge size_t, and the next call
// writes off the end of the stack frame. This keeps the cursor honest instead.
struct Label {
    char  buf[192];
    size_t len = 0;
    Label() { buf[0] = '\0'; }

    bool empty() const { return len == 0; }
    const char* c_str() const { return buf; }

    void sep(char c = ' ') {
        if (len == 0 || len + 1 >= sizeof(buf)) return;
        buf[len++] = c;
        buf[len]   = '\0';
    }

    void addf(const char* fmt, ...) {
        if (len + 1 >= sizeof(buf)) return;
        va_list ap;
        va_start(ap, fmt);
        int n = vsnprintf(buf + len, sizeof(buf) - len, fmt, ap);
        va_end(ap);
        if (n < 0) { buf[len] = '\0'; return; }
        size_t room = sizeof(buf) - len - 1;
        len += ((size_t)n > room) ? room : (size_t)n;  // clamp, never overrun
        buf[len] = '\0';
    }
};

// text with a 1px shadow, centred on cx
static void draw_label(ImDrawList* dl, float cx, float y, const char* text, ImU32 col) {
    ImVec2 ts = ImGui::CalcTextSize(text);
    dl->AddText({ cx - ts.x * 0.5f + 1.f, y + 1.f }, IM_COL32(0, 0, 0, 180), text);
    dl->AddText({ cx - ts.x * 0.5f,       y       }, col, text);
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

    if (cfg.box_fill)
        dl->AddRectFilled(tl, br, (col & 0x00FFFFFF) | 0x14000000); // box colour at ~8%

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
    float len = std::sqrt(dx*dx + dy*dy);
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
// Shares aim_fov_to_px() with the aimbot so the ring always matches where the
// aim actually locks. It used to keep its own copy of the camera FOV, which
// drifted out of step with aim.cpp the moment either was calibrated.
float aim_fov_to_px(float fov_deg, float screen_h); // aim.cpp

static void draw_fov_circle(ImDrawList* dl, float cx, float cy, float sh,
                             float aim_fov_deg, const EspConfig& cfg)
{
    if (!cfg.aim_fov_circle) return;
    float fov_px = aim_fov_to_px(aim_fov_deg, sh);
    if (!std::isfinite(fov_px) || fov_px < 2.f || fov_px > sh * 2.f) return;
    dl->AddCircle({ cx, cy }, fov_px, to_imcol(cfg.col_fov_circle), 64, 1.0f);
}

// ── Player ESP ────────────────────────────────────────────────────────────────
// Box runs from player origin (feet) to origin + head height, projected; its
// half-width is a fraction of the resulting screen height.
//
// col_invisible is never used: deciding whether a player is actually visible
// needs a line-of-sight query, and that means poking the game's physics — a
// write. Not worth a ban, so every live player gets col_visible.
static constexpr float PLAYER_HEAD_HEIGHT_M  = 1.72f; // [UNCALIBRATED]
static constexpr float PLAYER_BOX_WIDTH_FRAC = 0.38f; // [UNCALIBRATED]

void esp_draw_players(const std::vector<PlayerData>& players,
                      const PlayerData& local,
                      const CameraData& cam,
                      const Matrix4x4& view_proj)
{
    auto& cfg = Config::get().esp;
    if (!cfg.enabled) return;

    auto& ov  = Overlay::get();
    float sw  = (float)ov.width();
    float sh  = (float)ov.height();
    if (sw < 1.f || sh < 1.f) return;
    auto* dl  = ImGui::GetBackgroundDrawList();

    // Distances are measured from the local player, but one failed read of the
    // local PlayerEntityModel used to leave local zeroed — so every distance was
    // measured from world origin, the filter culled everyone, and the ESP looked
    // switched off. The camera is always valid here, so fall back to it.
    const Vec3 origin = local.is_valid ? local.position : cam.position;

    draw_fov_circle(dl, sw * 0.5f, sh * 0.5f, sh, Config::get().aim.fov, cfg);

    for (const auto& p : players) {
        if (!p.is_valid) continue;
        if (p.is_dead && !cfg.show_dead) continue;

        float dist = (p.position - origin).length();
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

        // abs: looking down at someone from above puts feet above head on screen,
        // and the signed version went negative and skipped them entirely.
        float box_h = std::fabs(feet_s.y - head_s.y);
        if (box_h < 4.f) continue;
        float top_y  = std::min(head_s.y, feet_s.y);
        float bot_y  = std::max(head_s.y, feet_s.y);
        float box_cx = (head_s.x + feet_s.x) * 0.5f;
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
            draw_player_box(dl, box_cx, top_y, bot_y, box_w, cfg, col);

        // ── Skeleton ──────────────────────────────────────────────────────────
        if (cfg.skeleton && !p.is_dead)
            draw_skeleton(dl, head_s, feet_s, skel_col);

        // ── Snapline from screen bottom-center to player feet ─────────────────
        if (cfg.snapline) {
            ImU32 snap_col = to_imcol(cfg.col_snapline);
            dl->AddLine({ sw * 0.5f, sh }, { feet_s.x, feet_s.y }, snap_col, 1.0f);
        }

        // ── Health bar, left of box ───────────────────────────────────────────
        // Stuck at full: there is no health field in PlayerData yet, so this is
        // honest-but-useless until the offset comes out of the dump. Drawing it
        // at a made-up fraction would be worse.
        if (cfg.health_bar) {
            draw_vertical_bar(dl, box_cx - box_w - 5.f, top_y, bot_y, 1.f,
                              IM_COL32(50, 230, 90, 220),
                              IM_COL32(0,  0,   0,  160));
        }

        // ── Armor bar, right of box ───────────────────────────────────────────
        // has_armor is a bool, so it's full or empty — no fraction available.
        if (cfg.armor_bar) {
            draw_vertical_bar(dl, box_cx + box_w + 2.f, top_y, bot_y,
                              p.has_armor ? 1.f : 0.f,
                              IM_COL32(90, 160, 255, 220),
                              IM_COL32(0,  0,   0,  160));
        }

        // ── Label above the box ───────────────────────────────────────────────
        {
            Label lbl;
            // entity_id stands in for a name until a name field is dumped
            if (cfg.name)                            lbl.addf("[%d]", p.entity_id);
            if (cfg.distance)                      { lbl.sep(); lbl.addf("%.0fm", dist); }
            if (cfg.in_vehicle_icon && p.in_vehicle) { lbl.sep(); lbl.addf("[V]"); }
            if (p.is_dead)                         { lbl.sep(); lbl.addf("[DEAD]"); }

            if (!lbl.empty()) {
                float ty = top_y - ImGui::GetTextLineHeight() - 2.f;
                draw_label(dl, box_cx, ty, lbl.c_str(), col);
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
    if (sw < 1.f || sh < 1.f) return;
    auto* dl  = ImGui::GetBackgroundDrawList();

    // No local player read yet? Don't distance-filter at all rather than
    // measuring from world origin and culling the whole map.
    const bool  have_origin = local.is_valid;
    const Vec3  origin      = local.position;

    for (const auto& v : vehicles) {
        if (!v.is_valid) continue;

        float dist = have_origin ? (v.position - origin).length() : 0.f;
        if (have_origin && dist > cfg.max_distance) continue;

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

        float box_h = std::fabs(floor_s.y - roof_s.y);
        if (box_h < 3.f) continue;

        float top_y  = std::min(roof_s.y, floor_s.y);
        float bot_y  = std::max(roof_s.y, floor_s.y);
        float box_cx = (roof_s.x + floor_s.x) * 0.5f;
        float box_w  = box_h * VEH_WIDTH_FRAC;

        bool  moving  = std::fabs(v.speed_kmh) > 2.f;
        ImU32 box_col = moving ? to_imcol(cfg.col_moving) : to_imcol(cfg.col_parked);
        ImU32 arr_col = to_imcol(cfg.col_arrow);

        // ── Box ───────────────────────────────────────────────────────────────
        if (cfg.box) {
            ImVec2 tl = { box_cx - box_w, top_y };
            ImVec2 br = { box_cx + box_w, bot_y };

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
                v.position.x + std::sin(yaw_rad) * ARROW_WORLD_LEN,
                v.position.y + VEH_HEIGHT_M * 0.5f,
                v.position.z + std::cos(yaw_rad) * ARROW_WORLD_LEN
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

        // ── Tracer ────────────────────────────────────────────────────────────
        if (cfg.tracer) {
            dl->AddLine({ sw * 0.5f, sh },
                        { box_cx, (top_y + bot_y) * 0.5f },
                        box_col, 1.0f);
        }

        // ── Labels, stacked upward from the box ───────────────────────────────
        {
            Label line1;
            if (cfg.speed)        line1.addf("%.0f km/h", v.speed_kmh);
            if (cfg.engine_state) { line1.sep(); line1.addf(v.engine_on ? "[ENG:ON]" : "[ENG:OFF]"); }
            if (cfg.show_distance && have_origin) { line1.sep(); line1.addf("%.0fm", dist); }

            // driver id needs a CarClientModel driver field we don't have yet
            Label line2;
            if (cfg.driver_name && v.car_id) line2.addf("#%d", v.car_id);

            float lh = ImGui::GetTextLineHeight();
            float y  = top_y - lh - 2.f;
            if (!line2.empty()) {
                draw_label(dl, box_cx, y, line2.c_str(), IM_COL32(180,180,180,255));
                y -= lh + 1.f;
            }
            if (!line1.empty())
                draw_label(dl, box_cx, y, line1.c_str(), IM_COL32_WHITE);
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
    if (sw < 1.f || sh < 1.f) return;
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

        // ── Label below the marker ────────────────────────────────────────────
        {
            Label lbl;
            if (cfg.show_dist)             lbl.addf("%.0fm", loot.dist);
            if (cfg.show_id)             { lbl.sep(); lbl.addf("#%d", loot.id); }
            if (!lbl.empty())
                draw_label(dl, screen.x, screen.y + R_OUTER + 2.f, lbl.c_str(), col);
        }

        ++drawn;
    }
}
