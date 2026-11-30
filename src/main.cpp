#include "console_hud.h"   // must be first — allocates console before anything
#include "memory.h"
#include "resolver.h"
#include "gom.h"
#include "entity_reader.h"
#include "config.h"
#include "overlay.h"
#include "gaster_math.h"

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>
#include <windows.h>
#include <cstdio>
#include <cstdarg>
#include <string>
#include <vector>
#include <cmath>
#include <thread>
#include <chrono>

void esp_draw_players(const std::vector<PlayerData>&, const PlayerData&,
                      const CameraData&, const Matrix4x4&);
void esp_draw_vehicles(const std::vector<VehicleData>&, const PlayerData&,
                       const Matrix4x4&);
void esp_draw_loots(const std::vector<LootData>&, const Matrix4x4&);
void radar_draw(const std::vector<PlayerData>&, const std::vector<VehicleData>&,
                const PlayerData&, const CameraData&);
// takes the same VP matrix as the ESP so both agree on where things are
void aim_update(const std::vector<PlayerData>&, const PlayerData&,
                const CameraData&, const Matrix4x4&);
void aim_release_held();
float aim_fov_to_px(float fov_deg, float screen_h);
int32_t entity_reader_last_dict_count();

static constexpr const char* CONFIG_PATH = "config/default.json";
static constexpr const char* PIN_PATH    = "config/build_pin.json";

// ── Style setup ───────────────────────────────────────────────────────────────
static void apply_dark_style() {
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding    = 6.f;
    s.FrameRounding     = 4.f;
    s.ScrollbarRounding = 4.f;
    s.GrabRounding      = 4.f;
    s.TabRounding       = 4.f;
    s.WindowBorderSize  = 1.f;
    s.FrameBorderSize   = 0.f;
    s.WindowPadding     = {12.f, 10.f};
    s.FramePadding      = {8.f,  4.f};
    s.ItemSpacing       = {8.f,  6.f};
    s.IndentSpacing     = 16.f;

    ImVec4* c = s.Colors;
    c[ImGuiCol_WindowBg]         = {0.07f, 0.07f, 0.07f, 0.97f};
    c[ImGuiCol_ChildBg]          = {0.09f, 0.09f, 0.09f, 1.00f};
    c[ImGuiCol_PopupBg]          = {0.08f, 0.08f, 0.08f, 0.97f};
    c[ImGuiCol_Border]           = {0.18f, 0.18f, 0.18f, 1.00f};
    c[ImGuiCol_TitleBg]          = {0.05f, 0.05f, 0.05f, 1.00f};
    c[ImGuiCol_TitleBgActive]    = {0.08f, 0.08f, 0.08f, 1.00f};
    c[ImGuiCol_TitleBgCollapsed] = {0.05f, 0.05f, 0.05f, 1.00f};
    c[ImGuiCol_CheckMark]        = {0.20f, 0.85f, 0.80f, 1.00f};
    c[ImGuiCol_SliderGrab]       = {0.20f, 0.75f, 0.70f, 1.00f};
    c[ImGuiCol_SliderGrabActive] = {0.25f, 0.90f, 0.85f, 1.00f};
    c[ImGuiCol_Button]           = {0.14f, 0.14f, 0.14f, 1.00f};
    c[ImGuiCol_ButtonHovered]    = {0.20f, 0.65f, 0.60f, 1.00f};
    c[ImGuiCol_ButtonActive]     = {0.20f, 0.85f, 0.80f, 1.00f};
    c[ImGuiCol_FrameBg]          = {0.12f, 0.12f, 0.12f, 1.00f};
    c[ImGuiCol_FrameBgHovered]   = {0.16f, 0.16f, 0.16f, 1.00f};
    c[ImGuiCol_FrameBgActive]    = {0.18f, 0.18f, 0.18f, 1.00f};
    c[ImGuiCol_Header]           = {0.14f, 0.14f, 0.14f, 1.00f};
    c[ImGuiCol_HeaderHovered]    = {0.18f, 0.60f, 0.55f, 1.00f};
    c[ImGuiCol_HeaderActive]     = {0.20f, 0.80f, 0.75f, 1.00f};
    c[ImGuiCol_Tab]              = {0.10f, 0.10f, 0.10f, 1.00f};
    c[ImGuiCol_TabHovered]       = {0.18f, 0.60f, 0.55f, 1.00f};
    c[ImGuiCol_TabActive]        = {0.14f, 0.75f, 0.70f, 1.00f};
    c[ImGuiCol_TabUnfocused]     = {0.08f, 0.08f, 0.08f, 1.00f};
    c[ImGuiCol_TabUnfocusedActive]={0.12f, 0.50f, 0.46f, 1.00f};
    c[ImGuiCol_Separator]        = {0.18f, 0.18f, 0.18f, 1.00f};
    c[ImGuiCol_Text]             = {0.90f, 0.90f, 0.90f, 1.00f};
    c[ImGuiCol_TextDisabled]     = {0.38f, 0.38f, 0.38f, 1.00f};
    c[ImGuiCol_ScrollbarBg]      = {0.07f, 0.07f, 0.07f, 1.00f};
    c[ImGuiCol_ScrollbarGrab]    = {0.20f, 0.20f, 0.20f, 1.00f};
}

// ── Toggle button helper ──────────────────────────────────────────────────────
static void toggle_btn(const char* label, bool& val) {
    ImVec4 on  = {0.15f, 0.80f, 0.72f, 1.f};
    ImVec4 off = {0.18f, 0.18f, 0.18f, 1.f};
    ImGui::PushStyleColor(ImGuiCol_Button,        val ? on  : off);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, val ? ImVec4{0.20f,0.95f,0.85f,1.f} : ImVec4{0.24f,0.24f,0.24f,1.f});
    ImGui::PushStyleColor(ImGuiCol_ButtonActive,  on);
    if (ImGui::Button(label, {ImGui::GetContentRegionAvail().x, 24.f}))
        val = !val;
    ImGui::PopStyleColor(3);
}

// ── Status bar HUD (always visible) ──────────────────────────────────────────
static void draw_status_bar(const BattleState& bs, const PlayerData& local, int sw) {
    auto* dl = ImGui::GetBackgroundDrawList();
    auto& cfg = Config::get();

    float bar_y = ImGui::GetIO().DisplaySize.y - 26.f;
    dl->AddRectFilled({0.f, bar_y}, {(float)sw, bar_y + 26.f},
                      IM_COL32(10, 10, 10, 210));
    dl->AddLine({0.f, bar_y}, {(float)sw, bar_y}, IM_COL32(40, 40, 40, 255), 1.f);

    // Left: battle state
    const char* state = bs.in_battle ? "IN BATTLE" : "LOBBY";
    ImU32 state_col = bs.in_battle ? IM_COL32(50,220,180,255) : IM_COL32(140,140,140,255);
    dl->AddText({8.f, bar_y + 5.f}, state_col, state);

    // Mid: active features
    int off = 120;
    auto feat = [&](const char* name, bool on) {
        ImU32 col = on ? IM_COL32(50,220,180,255) : IM_COL32(60,60,60,255);
        dl->AddText({(float)off, bar_y + 5.f}, col, name);
        off += (int)ImGui::CalcTextSize(name).x + 12;
    };
    feat("ESP",    cfg.esp.enabled);
    feat("VEH",    cfg.vehicle_esp.enabled);
    feat("LOOT",   cfg.loot_esp.enabled);
    feat("AIM",    cfg.aim.enabled);
    feat("RADAR",  cfg.radar.enabled);

    // Right: whether we actually have a local player, then the hotkeys.
    char buf[96];
    snprintf(buf, sizeof(buf), "%s  |  INSERT menu  |  F11 diag",
             local.is_valid ? "local ok" : "no local");
    ImVec2 ts = ImGui::CalcTextSize(buf);
    dl->AddText({(float)sw - ts.x - 8.f, bar_y + 5.f},
                local.is_valid ? IM_COL32(100,100,100,255) : IM_COL32(200,140,40,255),
                buf);
}

// ── Main menu ─────────────────────────────────────────────────────────────────
static bool g_show_menu = false;
static int  g_tab       = 0;

static void draw_menu() {
    auto& cfg = Config::get();

    ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoScrollbar |
        ImGuiWindowFlags_NoCollapse;

    ImGui::SetNextWindowSize({340.f, 420.f}, ImGuiCond_Always);
    ImGui::SetNextWindowPos({20.f, 20.f}, ImGuiCond_Once);

    if (!ImGui::Begin("  Gaster_rr  ##main", &g_show_menu, flags)) {
        ImGui::End(); return;
    }

    if (ImGui::BeginTabBar("tabs")) {
        if (ImGui::BeginTabItem("ESP"))     { g_tab = 0; ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("VEHICLE")) { g_tab = 1; ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("LOOT"))    { g_tab = 5; ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("AIM"))     { g_tab = 2; ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("RADAR"))   { g_tab = 3; ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("MISC"))    { g_tab = 4; ImGui::EndTabItem(); }
        ImGui::EndTabBar();
    }
    ImGui::Spacing();

    // ── ESP tab ───────────────────────────────────────────────────────────────
    if (g_tab == 0) {
        toggle_btn(cfg.esp.enabled ? "ESP  [ON]" : "ESP  [OFF]", cfg.esp.enabled);
        ImGui::Spacing();
        ImGui::BeginDisabled(!cfg.esp.enabled);

        // Box style
        ImGui::Text("Box");
        ImGui::Columns(2, "espcols", false);
        ImGui::Checkbox("Box##e",           &cfg.esp.box);
        ImGui::Checkbox("Corner style##e",  &cfg.esp.box_corner_style);
        ImGui::Checkbox("Fill##e",          &cfg.esp.box_fill);
        ImGui::NextColumn();
        ImGui::Checkbox("Skeleton##e",      &cfg.esp.skeleton);
        ImGui::Checkbox("Health bar##e",    &cfg.esp.health_bar);
        ImGui::Checkbox("Armor bar##e",     &cfg.esp.armor_bar);
        ImGui::Columns(1);
        ImGui::SliderFloat("Thickness##e",    &cfg.esp.box_thickness,   0.5f, 4.f,   "%.1f");
        ImGui::SliderFloat("Corner len##e",   &cfg.esp.corner_len_frac, 0.1f, 0.5f,  "%.2f");

        ImGui::Spacing();
        ImGui::Text("Labels");
        ImGui::Columns(2, "espcols2", false);
        ImGui::Checkbox("Name (ID)##e",     &cfg.esp.name);
        ImGui::Checkbox("Distance##e",      &cfg.esp.distance);
        ImGui::NextColumn();
        ImGui::Checkbox("Snapline##e",      &cfg.esp.snapline);
        ImGui::Checkbox("In-vehicle [V]##e",&cfg.esp.in_vehicle_icon);
        ImGui::Columns(1);

        ImGui::Spacing();
        ImGui::Text("Filters");
        ImGui::Columns(2, "espcols3", false);
        ImGui::Checkbox("Show dead##e",     &cfg.esp.show_dead);
        ImGui::Checkbox("FOV circle##e",    &cfg.esp.aim_fov_circle);
        ImGui::NextColumn();
        ImGui::Checkbox("Dist filter##e",   &cfg.esp.visibility_check);
        ImGui::Columns(1);
        ImGui::SliderFloat("Max dist (m)##e", &cfg.esp.max_distance, 50.f, 800.f, "%.0f m");

        ImGui::Spacing();
        ImGui::Text("Colors");
        ImGui::ColorEdit4("Visible##ec",    &cfg.esp.col_visible.r,   ImGuiColorEditFlags_NoInputs);
        ImGui::SameLine();
        ImGui::ColorEdit4("Dead##ec",       &cfg.esp.col_dead.r,      ImGuiColorEditFlags_NoInputs);
        ImGui::SameLine();
        ImGui::ColorEdit4("Vehicle##ec",    &cfg.esp.col_in_vehicle.r,ImGuiColorEditFlags_NoInputs);
        ImGui::ColorEdit4("Skeleton##ec",   &cfg.esp.col_skeleton.r,  ImGuiColorEditFlags_NoInputs);
        ImGui::SameLine();
        ImGui::ColorEdit4("Snapline##ec",   &cfg.esp.col_snapline.r,  ImGuiColorEditFlags_NoInputs);
        ImGui::SameLine();
        ImGui::ColorEdit4("FOV##ec",        &cfg.esp.col_fov_circle.r,ImGuiColorEditFlags_NoInputs);
        ImGui::EndDisabled();
    }

    // ── Vehicle tab ───────────────────────────────────────────────────────────
    if (g_tab == 1) {
        toggle_btn(cfg.vehicle_esp.enabled ? "VEHICLE ESP  [ON]" : "VEHICLE ESP  [OFF]",
                   cfg.vehicle_esp.enabled);
        ImGui::Spacing();
        ImGui::BeginDisabled(!cfg.vehicle_esp.enabled);

        ImGui::Text("Box");
        ImGui::Columns(2, "vcols", false);
        ImGui::Checkbox("Box##v",          &cfg.vehicle_esp.box);
        ImGui::Checkbox("Corner style##v", &cfg.vehicle_esp.box_corner_style);
        ImGui::NextColumn();
        ImGui::Checkbox("Heading arrow##v",&cfg.vehicle_esp.heading_arrow);
        ImGui::Checkbox("Tracer##v",       &cfg.vehicle_esp.tracer);
        ImGui::Columns(1);
        ImGui::SliderFloat("Thickness##v",    &cfg.vehicle_esp.box_thickness,   0.5f, 4.f,  "%.1f");
        ImGui::SliderFloat("Corner len##v",   &cfg.vehicle_esp.corner_len_frac, 0.1f, 0.5f, "%.2f");

        ImGui::Spacing();
        ImGui::Text("Labels");
        ImGui::Columns(2, "vcols2", false);
        ImGui::Checkbox("Speed##v",        &cfg.vehicle_esp.speed);
        ImGui::Checkbox("Engine##v",       &cfg.vehicle_esp.engine_state);
        ImGui::NextColumn();
        ImGui::Checkbox("Driver##v",       &cfg.vehicle_esp.driver_name);
        ImGui::Checkbox("Distance##v",     &cfg.vehicle_esp.show_distance);
        ImGui::Columns(1);

        ImGui::Spacing();
        ImGui::SliderFloat("Max dist (m)##v", &cfg.vehicle_esp.max_distance, 50.f, 800.f, "%.0f m");
        ImGui::Spacing();
        ImGui::Text("Colors");
        ImGui::ColorEdit4("Moving##vc",  &cfg.vehicle_esp.col_moving.r, ImGuiColorEditFlags_NoInputs);
        ImGui::SameLine();
        ImGui::ColorEdit4("Parked##vc",  &cfg.vehicle_esp.col_parked.r, ImGuiColorEditFlags_NoInputs);
        ImGui::SameLine();
        ImGui::ColorEdit4("Arrow##vc",   &cfg.vehicle_esp.col_arrow.r,  ImGuiColorEditFlags_NoInputs);
        ImGui::EndDisabled();
    }

    // ── Aim tab ───────────────────────────────────────────────────────────────
    if (g_tab == 2) {
        toggle_btn(cfg.aim.enabled ? "AIMBOT  [ON]" : "AIMBOT  [OFF]", cfg.aim.enabled);
        ImGui::Spacing();
        ImGui::BeginDisabled(!cfg.aim.enabled);

        // Only the buttons that make sense to hold while shooting.
        static const char* KEY_NAMES[] = { "M2 (right)", "M3 (middle)", "M4 (side)", "M5 (side)", "ALT" };
        static const int   KEY_CODES[] = { VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2, VK_MENU };
        int key_idx = 0;
        for (int i = 0; i < 5; ++i) if (KEY_CODES[i] == cfg.aim.hold_key) key_idx = i;
        if (ImGui::Combo("Hold key##a", &key_idx, KEY_NAMES, 5))
            cfg.aim.hold_key = KEY_CODES[key_idx];

        ImGui::Spacing();
        ImGui::SliderFloat("FOV (deg)##a",   &cfg.aim.fov,          1.f, 30.f,  "%.1f");
        ImGui::SliderFloat("Smoothing##a",   &cfg.aim.smoothing,    1.f, 50.f,  "%.1f");
        ImGui::SliderFloat("Max dist (m)##a",&cfg.aim.max_distance, 10.f, 1000.f, "%.0f m");

        ImGui::Spacing();
        ImGui::Text("Server safety");
        ImGui::SliderFloat("Max move (px/f)##a", &cfg.aim.max_move_px, 2.f, 60.f, "%.0f px");
        ImGui::TextDisabled("Lower this if your aim gets pulled back.");

        ImGui::Spacing();
        ImGui::Text("Humanization");
        ImGui::SliderFloat("Jitter X##a", &cfg.aim.jitter_x, 0.f, 3.f, "%.2f");
        ImGui::SliderFloat("Jitter Y##a", &cfg.aim.jitter_y, 0.f, 3.f, "%.2f");
        ImGui::TextDisabled("Scales down as the crosshair closes, so a settled");
        ImGui::TextDisabled("aim sends nothing at all.");

        ImGui::Spacing();
        ImGui::Checkbox("Target dead bodies##a", &cfg.aim.target_dead);

        ImGui::Spacing();
        ImGui::TextDisabled("Projection shared with the ESP -- if boxes sit right,");
        ImGui::TextDisabled("so does the aim. Calibrate camera FOV in MISC.");
        ImGui::TextDisabled("Every value here is still a guess.");
        ImGui::EndDisabled();
    }

    // ── Radar tab ─────────────────────────────────────────────────────────────
    if (g_tab == 3) {
        toggle_btn(cfg.radar.enabled ? "RADAR  [ON]" : "RADAR  [OFF]", cfg.radar.enabled);
        ImGui::Spacing();
        ImGui::BeginDisabled(!cfg.radar.enabled);
        ImGui::SliderFloat("Range (m)##r",    &cfg.radar.range, 50.f,  500.f, "%.0f m");
        ImGui::SliderFloat("Size (px)##r",    &cfg.radar.size,  100.f, 400.f, "%.0f px");
        ImGui::SliderFloat("Pos X##r",        &cfg.radar.pos_x, 0.f,   600.f, "%.0f");
        ImGui::SliderFloat("Pos Y##r",        &cfg.radar.pos_y, 0.f,   600.f, "%.0f");
        ImGui::Spacing();
        ImGui::Checkbox("Players##r",  &cfg.radar.show_players);
        ImGui::SameLine();
        ImGui::Checkbox("Vehicles##r", &cfg.radar.show_vehicles);
        ImGui::Spacing();
        ImGui::Text("Colors");
        ImGui::ColorEdit4("Player##rc",  &cfg.radar.col_player.r,  ImGuiColorEditFlags_NoInputs);
        ImGui::SameLine();
        ImGui::ColorEdit4("Vehicle##rc", &cfg.radar.col_vehicle.r, ImGuiColorEditFlags_NoInputs);
        ImGui::SameLine();
        ImGui::ColorEdit4("Self##rc",    &cfg.radar.col_self.r,    ImGuiColorEditFlags_NoInputs);
        ImGui::EndDisabled();
    }

    // ── Loot tab ──────────────────────────────────────────────────────────────
    if (g_tab == 5) {
        auto& lc = cfg.loot_esp;
        toggle_btn(lc.enabled ? "LOOT ESP  [ON]" : "LOOT ESP  [OFF]", lc.enabled);
        ImGui::Spacing();
        ImGui::BeginDisabled(!lc.enabled);
        ImGui::Columns(2, "lcols", false);
        ImGui::Checkbox("Show distance##l", &lc.show_dist);
        ImGui::Checkbox("Show dot##l",      &lc.show_dot);
        ImGui::NextColumn();
        ImGui::Checkbox("Show ID##l",       &lc.show_id);
        ImGui::Columns(1);
        ImGui::Spacing();
        ImGui::SliderFloat("Max dist (m)##l", &lc.max_distance, 20.f, 400.f, "%.0f m");
        ImGui::SliderInt("Max items##l",       &lc.max_items,    8,   128);
        ImGui::Spacing();
        ImGui::Text("Color");
        ImGui::ColorEdit4("Loot##lc", &lc.col_loot.r, ImGuiColorEditFlags_NoInputs);
        ImGui::Spacing();
        ImGui::TextDisabled("Reads WorldEntitiesModel._loots (0x38)");
        ImGui::TextDisabled("LootModel.Transform=0x20 -> IPrimitiveData<float>");
        ImGui::TextDisabled("[UNCALIBRATED] max_distance -- tune in-game");
        ImGui::EndDisabled();
    }

    // ── Misc tab ──────────────────────────────────────────────────────────────
    if (g_tab == 4) {
        ImGui::Text("Overlay");
        ImGui::Spacing();
        bool sp = cfg.overlay.stream_proof;
        if (ImGui::Checkbox("Stream-proof (hide from capture)", &sp)) {
            cfg.overlay.stream_proof = sp;
            if (!Overlay::get().set_stream_proof(sp) && sp) {
                cfg.overlay.stream_proof = false; // OS refused; don't pretend
            }
        }
        if (cfg.overlay.stream_proof && !Overlay::get().stream_proof())
            ImGui::TextColored({1.f,0.5f,0.2f,1.f}, "refused by OS -- overlay IS capturable");

        ImGui::Spacing();
        ImGui::Text("Projection");
        ImGui::SliderFloat("Camera FOV##v", &cfg.view.camera_fov, 20.f, 150.f, "%.1f deg");
        ImGui::TextDisabled("Must match the game's vertical FOV. Drives ESP boxes,");
        ImGui::TextDisabled("aim delta and the FOV ring -- calibrate this first.");
        ImGui::Checkbox("Invert camera quaternion##v", &cfg.view.invert_camera_quat);
        ImGui::TextDisabled("Tick if the ESP is mirrored / behind you.");

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        if (ImGui::Button("Save profile", {150.f, 28.f})) cfg.save(CONFIG_PATH);
        ImGui::SameLine();
        if (ImGui::Button("Reload", {150.f, 28.f}))       cfg.load(CONFIG_PATH);

        ImGui::Spacing();
        auto& res = Resolver::get();
        ImGui::Text("Build: %s", res.state_str());
        if (res.state() != Resolver::State::Verified) {
            if (ImGui::Button("Pin this build", {150.f, 28.f})) {
                if (res.pin_current(PIN_PATH))
                    ConsoleHud::log_ok("Build pinned -- restart to verify");
                else
                    ConsoleHud::log_err("Pin failed (config/ not writable?)");
            }
            ImGui::TextDisabled("Only pin once you've confirmed the offsets");
            ImGui::TextDisabled("actually work on this build.");
        }

        ImGui::Spacing();
        ImGui::TextDisabled("Catalog: %s", res.catalog_version().c_str());
        ImGui::TextDisabled("END = quit");
    }

    ImGui::End();
}

// ── Diagnostics window ────────────────────────────────────────────────────────
// Separate from the menu and toggled on its own, because the question it answers
// ("nothing is drawing, which hop is dead?") is exactly when the menu's own
// numbers are not enough.
static bool g_show_diag = false;

static void draw_diag(const BattleState& bs, const PlayerData& local,
                      const CameraData& cam,
                      size_t n_players, size_t n_vehicles, size_t n_loots)
{
    ImGui::SetNextWindowSize({400.f, 330.f}, ImGuiCond_Always);
    ImGui::SetNextWindowPos({380.f, 20.f}, ImGuiCond_Once);
    if (!ImGui::Begin("  diagnostics  ##diag", &g_show_diag,
                      ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse)) {
        ImGui::End();
        return;
    }

    auto& mem = Memory::get();
    auto ok = [](bool v) { return v ? ImVec4{0.2f,0.9f,0.4f,1.f} : ImVec4{0.9f,0.3f,0.2f,1.f}; };
    auto row = [&](const char* name, bool good, const char* fmt, ...) {
        ImGui::TextColored(ok(good), good ? "[ok]" : "[--]");
        ImGui::SameLine(52.f);
        ImGui::Text("%-18s", name);
        ImGui::SameLine(190.f);
        va_list ap; va_start(ap, fmt);
        ImGui::TextV(fmt, ap);
        va_end(ap);
    };

    ImGui::TextDisabled("process");
    row("attached",   mem.is_valid(), "pid %lu", (unsigned long)mem.pid());
    row("module",     mem.base() != 0, "%016llX  %llu MB",
        (unsigned long long)mem.base(),
        (unsigned long long)(mem.module_size() / (1024 * 1024)));

    ImGui::Spacing();
    ImGui::TextDisabled("chain");
    row("GameModel slot", GOM::get().ready(),   "%016llX", (unsigned long long)Resolver::get().game_model_va());
    row("GameModel",      bs.game_model != 0,      "%016llX", (unsigned long long)bs.game_model);
    row("BattleModel",    bs.battle_model != 0,    "%016llX", (unsigned long long)bs.battle_model);
    row("BattleEntities", bs.battle_entities != 0, "%016llX", (unsigned long long)bs.battle_entities);
    row("WorldEntities",  bs.world_entities != 0,  "%016llX", (unsigned long long)bs.world_entities);
    row("VehiclesModel",  bs.vehicles_client != 0, "%016llX", (unsigned long long)bs.vehicles_client);
    row("BattleCamera",   bs.battle_camera != 0,   "%016llX", (unsigned long long)bs.battle_camera);
    row("local Player",   bs.local_player != 0,    "%016llX", (unsigned long long)bs.local_player);

    if (bs.failed_at) {
        ImGui::Spacing();
        ImGui::TextColored({1.f,0.4f,0.2f,1.f}, "stops at: %s", bs.failed_at);
    }

    ImGui::Spacing();
    ImGui::TextDisabled("reads");
    row("camera",   cam.is_valid,   "pos %.0f %.0f %.0f", cam.position.x, cam.position.y, cam.position.z);
    row("local",    local.is_valid, "id %d", local.entity_id);
    row("players",  n_players  > 0, "%zu", n_players);
    row("vehicles", n_vehicles > 0, "%zu", n_vehicles);
    row("loots",    n_loots    > 0, "%zu", n_loots);
    row("dict count probe", entity_reader_last_dict_count() >= 0,
        "%d", entity_reader_last_dict_count());

    ImGui::Spacing();
    ImGui::TextDisabled("projection");
    ImGui::Text("fov %.1f deg  ->  ring r=%.0f px",
                Config::get().aim.fov,
                aim_fov_to_px(Config::get().aim.fov, (float)Overlay::get().height()));
    ImGui::TextDisabled("Boxes drifting off players = camera FOV is wrong.");

    ImGui::End();
}

// ── Main ──────────────────────────────────────────────────────────────────────
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {

    // ── Console HUD: very first thing — gives visible feedback for every step ─
    ConsoleHud::init();
    ConsoleHud::log_info("Gaster_rr starting up...");
    ConsoleHud::separator();

    // ── Attach loop ───────────────────────────────────────────────────────────
    // Try multiple process name variants (case-insensitive inside Memory::init).
    // No MessageBox — console logs everything. Press ENTER to retry.
    static const wchar_t* CANDIDATES[] = {
        L"ROB RUN.exe",
        L"RobRun.exe",
        L"robrun.exe",
    };

    {
        bool attached = false;
        while (!attached) {
            ConsoleHud::log("Scanning for ROB RUN process...", ConsoleHud::COL_YELLOW);
            for (auto* name : CANDIDATES) {
                char cand_buf[128];
                size_t converted = 0;
                wcstombs_s(&converted, cand_buf, sizeof(cand_buf), name, _TRUNCATE);
                char try_buf[160];
                snprintf(try_buf, sizeof(try_buf), "  Trying: %s", cand_buf);
                ConsoleHud::log(try_buf, ConsoleHud::COL_GRAY);

                if (Memory::get().init(name)) {
                    char ok_buf[256];
                    snprintf(ok_buf, sizeof(ok_buf),
                             "Attached to %s  |  GameAssembly.dll base=0x%016llX  size=0x%llX",
                             cand_buf,
                             (unsigned long long)Memory::get().base(),
                             (unsigned long long)Memory::get().module_size());
                    ConsoleHud::log_ok(ok_buf);
                    attached = true;
                    break;
                }
            }

            if (!attached) {
                ConsoleHud::log_warn("Process not found. Launch ROB RUN, then press ENTER to retry (or close this window to exit).");
                // Block on ENTER — no popup, no busy-wait, no Sleep
                // ReadConsole on stdin; FreeConsole users who close the window exit naturally
                HANDLE hin = GetStdHandle(STD_INPUT_HANDLE);
                DWORD mode = 0;
                GetConsoleMode(hin, &mode);
                SetConsoleMode(hin, mode | ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT);
                char dummy[4];
                DWORD read = 0;
                ReadFile(hin, dummy, sizeof(dummy), &read, nullptr);
            }
        }
    }

    ConsoleHud::separator();

    // ── Build check ───────────────────────────────────────────────────────────
    // Compares the running GameAssembly against the build the offsets were taken
    // from. Nothing pinned yet = UNVERIFIED, which is not the same as OK.
    ConsoleHud::log("Checking game build...", ConsoleHud::COL_YELLOW);
    auto& res = Resolver::get();
    Resolver::State vstate = res.init(PIN_PATH);
    char ver_buf[320];
    switch (vstate) {
        case Resolver::State::Verified:
            snprintf(ver_buf, sizeof(ver_buf), "Build matches pin, catalog %s",
                     res.catalog_version().c_str());
            ConsoleHud::log_ok(ver_buf);
            break;
        case Resolver::State::Unverified:
            snprintf(ver_buf, sizeof(ver_buf),
                     "Build NOT pinned (%s) -- offsets are unverified against this build. "
                     "MISC tab -> 'Pin this build' once you trust them.",
                     res.current().to_string().c_str());
            ConsoleHud::log_warn(ver_buf);
            break;
        case Resolver::State::Mismatch:
            snprintf(ver_buf, sizeof(ver_buf),
                     "Build CHANGED -- pinned %s, running %s. Offsets are stale; "
                     "features disabled until re-dumped.",
                     res.expected().to_string().c_str(),
                     res.current().to_string().c_str());
            ConsoleHud::log_err(ver_buf);
            break;
    }
    bool version_ok = res.version_ok();

    // ── Load config ───────────────────────────────────────────────────────────
    ConsoleHud::log("Loading config...", ConsoleHud::COL_YELLOW);
    if (Config::get().load(CONFIG_PATH))
        ConsoleHud::log_ok("Config loaded");
    else
        ConsoleHud::log_warn("No config file -- using defaults (saved on exit)");

    // ── Find game window ──────────────────────────────────────────────────────
    ConsoleHud::log("Searching for game window...", ConsoleHud::COL_YELLOW);
    HWND game_hwnd = FindWindowW(nullptr, L"ROB RUN");
    if (!game_hwnd) game_hwnd = FindWindowW(nullptr, L"RobRun");
    if (!game_hwnd) game_hwnd = FindWindowW(L"UnityWndClass", nullptr);

    if (game_hwnd) {
        char hwnd_buf[64];
        snprintf(hwnd_buf, sizeof(hwnd_buf), "Game window found: HWND=0x%p", (void*)game_hwnd);
        ConsoleHud::log_ok(hwnd_buf);
    } else {
        ConsoleHud::log_warn("Game window not found -- overlay will cover primary monitor. ESP still works.");
    }

    // ── Init overlay ──────────────────────────────────────────────────────────
    ConsoleHud::log("Initialising D3D11 overlay...", ConsoleHud::COL_YELLOW);
    if (!Overlay::get().init(game_hwnd)) {
        ConsoleHud::log_err("FATAL: D3D11 overlay init failed. Check GPU driver. Exiting.");
        ConsoleHud::log_warn("Press ENTER to exit.");
        HANDLE hin = GetStdHandle(STD_INPUT_HANDLE);
        char dummy[4]; DWORD r = 0;
        ReadFile(hin, dummy, sizeof(dummy), &r, nullptr);
        return 1;
    }
    ConsoleHud::log_ok("Overlay ready (DWM alpha compositing, click-through)");

    apply_dark_style();
    if (Config::get().overlay.stream_proof &&
        !Overlay::get().set_stream_proof(true)) {
        ConsoleHud::log_warn("Capture exclusion refused by OS (needs Win10 2004+) "
                             "-- overlay WILL show up in recordings");
        Config::get().overlay.stream_proof = false;
    }

    // ── GOM: scan for GameModel static field ─────────────────────────────────
    // MUST be called once after memory init. Without this, game_model_ptr_va_=0
    // and GOM::update() returns false immediately on every tick.
    ConsoleHud::log("Scanning GameAssembly for GameModel TypeInfo...", ConsoleHud::COL_YELLOW);
    if (GOM::get().find_game_model()) {
        ConsoleHud::log_ok("GameModel static field found -- GOM chain ready");
    } else {
        ConsoleHud::log_warn("GameModel not found (lobby/loading? will retry each tick)");
        // Not fatal -- GOM::update() will return false until in battle.
        // find_game_model is re-tried below in the GOM tick when ptr is still 0.
    }

    ConsoleHud::separator();
    ConsoleHud::log_info("Running. INSERT = menu | F11 = diagnostics | END = exit");
    ConsoleHud::log_info("If nothing draws, open diagnostics -- it names the dead hop.");
    ConsoleHud::separator();

    // ── Main loop ─────────────────────────────────────────────────────────────
    BattleState    bs{};
    PlayerData     local{};
    CameraData     cam{};
    std::vector<PlayerData>  players;
    std::vector<VehicleData> vehicles;
    std::vector<LootData>    loots;

    static ULONGLONG last_gom_tick    = 0;
    static ULONGLONG last_entity_tick = 0;
    static ULONGLONG last_log_tick    = 0;    // throttle console spam

    while (true) {
        // ── Menu toggle ───────────────────────────────────────────────────────
        static bool insert_prev = false;
        bool insert_now = (GetAsyncKeyState(Config::get().overlay.hotkey_menu) & 0x8000) != 0;
        if (insert_now && !insert_prev) {
            g_show_menu = !g_show_menu;
            HWND ov = Overlay::get().hwnd();
            if (ov) {
                LONG ex = GetWindowLongW(ov, GWL_EXSTYLE);
                if (g_show_menu) {
                    // Menu open: allow mouse clicks on overlay + let it receive input
                    // Remove WS_EX_TRANSPARENT (click-through) and WS_EX_NOACTIVATE
                    // so ImGui receives mouse events properly.
                    ex &= ~WS_EX_TRANSPARENT;
                    ex &= ~WS_EX_NOACTIVATE;
                    SetWindowLongW(ov, GWL_EXSTYLE, ex);
                    SetForegroundWindow(ov);
                } else {
                    // Menu closed: restore click-through and no-activate
                    ex |= WS_EX_TRANSPARENT;
                    ex |= WS_EX_NOACTIVATE;
                    SetWindowLongW(ov, GWL_EXSTYLE, ex);
                    // Give focus back to the game window
                    HWND game = FindWindowW(nullptr, L"ROB RUN");
                    if (!game) game = FindWindowW(L"UnityWndClass", nullptr);
                    if (game) SetForegroundWindow(game);
                }
            }
        }
        insert_prev = insert_now;

        // F11 toggles diagnostics. Deliberately separate from the menu: the
        // point is to read it while the game has focus and nothing is drawing.
        static bool diag_prev = false;
        bool diag_now = (GetAsyncKeyState(VK_F11) & 0x8000) != 0;
        if (diag_now && !diag_prev) g_show_diag = !g_show_diag;
        diag_prev = diag_now;

        // ── GOM walk, twice a second: the GameModel pointer is stable ────────
        ULONGLONG now = GetTickCount64();
        if (now - last_gom_tick > 500) {
            bool was_battle = bs.in_battle;
            const char* prev_fail = bs.failed_at;

            // find_game_model() short-circuits once it has the slot, so retrying
            // here just covers the case where we started up in the menu.
            if (!GOM::get().ready()) GOM::get().find_game_model();
            GOM::get().update(bs);
            last_gom_tick = now;

            if (bs.in_battle != was_battle)
                bs.in_battle ? ConsoleHud::log_ok("In battle -- chain live")
                             : ConsoleHud::log_warn("Left battle");

            // Report a new break once rather than every tick, so the console
            // actually says which hop died instead of staying empty.
            if (bs.failed_at && bs.failed_at != prev_fail) {
                char fb[192];
                snprintf(fb, sizeof(fb), "chain stops at: %s", bs.failed_at);
                ConsoleHud::log_warn(fb);
            }
        }

        // ── Entity snapshot (~60 Hz) ──────────────────────────────────────────
        // Read entities whenever GOM chain is live (world_entities != 0),
        // even in freeroam/lobby — 'in_battle' is false there but entities exist.
        if (now - last_entity_tick > 16) {
            if (bs.world_entities || bs.in_battle) {
                EntityReader::read_local_player(bs, local);
                players  = EntityReader::read_all_players(bs, local.entity_id);
                vehicles = EntityReader::read_all_vehicles(bs);
                EntityReader::read_camera(bs, cam);
                if (bs.in_battle && Config::get().loot_esp.enabled)
                    loots = EntityReader::read_all_loots(bs, local.position);
                else
                    loots.clear();
            } else {
                players.clear();
                vehicles.clear();
                loots.clear();
                local = {};
                cam   = {};
            }
            last_entity_tick = now;
        }

        // ── Heartbeat every 5 s whenever the chain is up ─────────────────────
        // Logs cam/local validity too: "0 players" with cam=0 is a camera
        // problem, with cam=1 it's the entity dictionary. Different fixes.
        if ((bs.world_entities || bs.in_battle) && (now - last_log_tick > 5000)) {
            char frame_buf[192];
            snprintf(frame_buf, sizeof(frame_buf),
                     "players=%d vehicles=%d loots=%d | local=%d cam=%d | dict_count=%d",
                     (int)players.size(), (int)vehicles.size(), (int)loots.size(),
                     (int)local.is_valid, (int)cam.is_valid,
                     (int)entity_reader_last_dict_count());
            ConsoleHud::log(frame_buf, ConsoleHud::COL_GRAY);
            last_log_tick = now;
        }

        // ── Sync overlay window to game ───────────────────────────────────────
        Overlay::get().sync_to_target();

        // ── Render ────────────────────────────────────────────────────────────
        if (!Overlay::get().begin_frame()) {
            // WM_QUIT means shut down. The old code slept and retried, so a
            // closed overlay spun here forever instead of exiting.
            if (Overlay::get().quit_requested()) {
                ConsoleHud::log_warn("Overlay closed -- shutting down");
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }

        // Build banner: red and blocking on a real mismatch, amber and
        // non-blocking when simply unpinned. Silent once verified.
        if (vstate != Resolver::State::Verified) {
            auto* dl = ImGui::GetBackgroundDrawList();
            const bool hard = (vstate == Resolver::State::Mismatch);
            const char* msg = hard
                ? "GAME BUILD CHANGED -- offsets stale, features disabled. Re-dump, then re-pin."
                : "BUILD NOT PINNED -- offsets unverified against this build (MISC -> Pin this build)";
            ImVec2 ts = ImGui::CalcTextSize(msg);
            int sw = Overlay::get().width();
            dl->AddRectFilled({0, 0}, {(float)sw, ts.y + 8.f},
                              hard ? IM_COL32(180, 0, 0, 220) : IM_COL32(150, 110, 0, 200));
            dl->AddText({(sw - ts.x) * 0.5f, 4.f}, IM_COL32_WHITE, msg);
        }

        // The camera is the only hard requirement. Gating on local.is_valid as
        // well meant one failed local-player read blanked every overlay; the
        // draw functions cope with a zeroed `local` themselves now.
        bool can_draw = version_ok && cam.is_valid;
        if (can_draw) {
            int sw_vp = Overlay::get().width();
            int sh_vp = Overlay::get().height();
            float aspect = (sh_vp > 0) ? (float)sw_vp / (float)sh_vp : 16.f / 9.f;

            auto& vcfg = Config::get().view;
            Quat cam_q = vcfg.invert_camera_quat ? quat_conjugate(cam.rotation)
                                                 : cam.rotation;
            Matrix4x4 view_m = view_matrix_from_quat(cam.position, cam_q);
            Matrix4x4 proj_m = build_proj_matrix(vcfg.camera_fov, aspect,
                                                 vcfg.near_z, vcfg.far_z);
            Matrix4x4 vp     = matrix_mul(proj_m, view_m);

            esp_draw_players(players, local, cam, vp);
            esp_draw_vehicles(vehicles, local, vp);
            if (bs.in_battle) esp_draw_loots(loots, vp); // loot dict is battle-only
            radar_draw(players, vehicles, local, cam);
            aim_update(players, local, cam, vp);
        }

        draw_status_bar(bs, local, Overlay::get().width());

        if (g_show_menu) draw_menu();
        if (g_show_diag)
            draw_diag(bs, local, cam, players.size(), vehicles.size(), loots.size());

        Overlay::get().end_frame();

        // ── Exit condition ────────────────────────────────────────────────────
        if (GetAsyncKeyState(VK_END) & 0x8000) {
            ConsoleHud::log_warn("END key pressed — shutting down...");
            break;
        }
        if (!Memory::get().is_alive()) {
            ConsoleHud::log_warn("Game process closed — shutting down...");
            break;
        }
    }

    aim_release_held();
    Config::get().save(CONFIG_PATH);
    Overlay::get().shutdown();
    ConsoleHud::close_console();
    return 0;
}
