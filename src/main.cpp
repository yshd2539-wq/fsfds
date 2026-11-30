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
#include <string>
#include <vector>
#include <cmath>
#include <thread>
#include <chrono>

// Forward declarations
void esp_draw_players(const std::vector<PlayerData>&, const PlayerData&,
                      const CameraData&, const Matrix4x4&);
void esp_draw_vehicles(const std::vector<VehicleData>&, const PlayerData&,
                       const Matrix4x4&);
void esp_draw_loots(const std::vector<LootData>&, const Matrix4x4&);
void radar_draw(const std::vector<PlayerData>&, const std::vector<VehicleData>&,
                const PlayerData&, const CameraData&);
void aim_update(const std::vector<PlayerData>&, const PlayerData&, const CameraData&);
void aim_release_held();

// ── Version gate ──────────────────────────────────────────────────────────────
// If the catalog version doesn't match, we enter degraded (read-only) mode:
// all features disabled, loud banner in overlay, no offsets used.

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
    // Base blacks / very dark greys
    c[ImGuiCol_WindowBg]         = {0.07f, 0.07f, 0.07f, 0.97f};
    c[ImGuiCol_ChildBg]          = {0.09f, 0.09f, 0.09f, 1.00f};
    c[ImGuiCol_PopupBg]          = {0.08f, 0.08f, 0.08f, 0.97f};
    c[ImGuiCol_Border]           = {0.18f, 0.18f, 0.18f, 1.00f};
    // Header / title
    c[ImGuiCol_TitleBg]          = {0.05f, 0.05f, 0.05f, 1.00f};
    c[ImGuiCol_TitleBgActive]    = {0.08f, 0.08f, 0.08f, 1.00f};
    c[ImGuiCol_TitleBgCollapsed] = {0.05f, 0.05f, 0.05f, 1.00f};
    // Accent: subtle cyan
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

    // Bottom bar: 24px tall
    float bar_y = ImGui::GetIO().DisplaySize.y - 26.f;
    dl->AddRectFilled({0.f, bar_y}, {(float)sw, bar_y + 26.f},
                      IM_COL32(10, 10, 10, 210));
    dl->AddLine({0.f, bar_y}, {(float)sw, bar_y}, IM_COL32(40, 40, 40, 255), 1.f);

    char buf[256];
    // Left: status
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

    // Right: pos + fps
    snprintf(buf, sizeof(buf), "%.0f FPS  |  INSERT = menu",
             ImGui::GetIO().Framerate);
    ImVec2 ts = ImGui::CalcTextSize(buf);
    dl->AddText({(float)sw - ts.x - 8.f, bar_y + 5.f},
                IM_COL32(100,100,100,255), buf);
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

    // Tab bar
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

        ImGui::Columns(2, "espcols", false);
        ImGui::Checkbox("Box",          &cfg.esp.box);
        ImGui::Checkbox("Skeleton",     &cfg.esp.skeleton);
        ImGui::Checkbox("Name",         &cfg.esp.name);
        ImGui::NextColumn();
        ImGui::Checkbox("Distance",     &cfg.esp.distance);
        ImGui::Checkbox("Snapline",     &cfg.esp.snapline);
        ImGui::Checkbox("Vis filter",   &cfg.esp.visibility_check);
        ImGui::Columns(1);

        ImGui::Spacing();
        ImGui::SliderFloat("Max dist (m)", &cfg.esp.max_distance, 50.f, 800.f, "%.0f m");
        ImGui::Spacing();
        ImGui::Text("Colors");
        ImGui::ColorEdit4("Visible##ec",   &cfg.esp.col_visible.r,   ImGuiColorEditFlags_NoInputs);
        ImGui::SameLine();
        ImGui::ColorEdit4("Invis##ec",     &cfg.esp.col_invisible.r, ImGuiColorEditFlags_NoInputs);
        ImGui::SameLine();
        ImGui::ColorEdit4("Dead##ec",      &cfg.esp.col_dead.r,      ImGuiColorEditFlags_NoInputs);

        ImGui::EndDisabled();
    }

    // ── Vehicle tab ───────────────────────────────────────────────────────────
    if (g_tab == 1) {
        toggle_btn(cfg.vehicle_esp.enabled ? "VEHICLE ESP  [ON]" : "VEHICLE ESP  [OFF]",
                   cfg.vehicle_esp.enabled);
        ImGui::Spacing();
        ImGui::BeginDisabled(!cfg.vehicle_esp.enabled);

        ImGui::Columns(2, "vcols", false);
        ImGui::Checkbox("Box##v",         &cfg.vehicle_esp.box);
        ImGui::Checkbox("Heading",        &cfg.vehicle_esp.heading_shade);
        ImGui::Checkbox("Tracer##v",      &cfg.vehicle_esp.tracer);
        ImGui::NextColumn();
        ImGui::Checkbox("Speed",          &cfg.vehicle_esp.speed);
        ImGui::Checkbox("Engine state",   &cfg.vehicle_esp.engine_state);
        ImGui::Checkbox("Driver name",    &cfg.vehicle_esp.driver_name);
        ImGui::Columns(1);

        ImGui::Spacing();
        ImGui::SliderFloat("Max dist (m)##v", &cfg.vehicle_esp.max_distance, 50.f, 800.f, "%.0f m");
        ImGui::Spacing();
        ImGui::Text("Colors");
        ImGui::ColorEdit4("Moving##vc", &cfg.vehicle_esp.col_moving.r, ImGuiColorEditFlags_NoInputs);
        ImGui::SameLine();
        ImGui::ColorEdit4("Parked##vc", &cfg.vehicle_esp.col_parked.r, ImGuiColorEditFlags_NoInputs);

        ImGui::EndDisabled();
    }

    // ── Aim tab ───────────────────────────────────────────────────────────────
    if (g_tab == 2) {
        toggle_btn(cfg.aim.enabled ? "AIMBOT  [ON]" : "AIMBOT  [OFF]", cfg.aim.enabled);
        ImGui::Spacing();
        ImGui::BeginDisabled(!cfg.aim.enabled);

        ImGui::Text("Hold key: MB4 (side button)");
        ImGui::Spacing();
        ImGui::SliderFloat("FOV (deg)##a",  &cfg.aim.fov,       1.f, 30.f,  "%.1f");
        ImGui::SliderFloat("Smoothing##a",  &cfg.aim.smoothing, 1.f, 50.f,  "%.1f");
        ImGui::SliderFloat("Jitter X##a",   &cfg.aim.jitter_x,  0.f, 2.f,   "%.2f");
        ImGui::SliderFloat("Jitter Y##a",   &cfg.aim.jitter_y,  0.f, 2.f,   "%.2f");
        ImGui::Spacing();
        ImGui::Checkbox("Visibility check##a", &cfg.aim.vis_check);
        ImGui::Spacing();
        ImGui::TextDisabled("All aim values [UNCALIBRATED]");
        ImGui::TextDisabled("Tune to server tolerance before shipping.");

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
        if (ImGui::Checkbox("Stream-proof (no capture)", &sp)) {
            cfg.overlay.stream_proof = sp;
            Overlay::get().set_stream_proof(sp);
        }
        ImGui::Checkbox("Show FPS", &cfg.overlay.show_fps);

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        if (ImGui::Button("Save profile", {150.f, 28.f}))
            cfg.save("config/default.json");
        ImGui::SameLine();
        if (ImGui::Button("Reload", {150.f, 28.f}))
            cfg.load("config/default.json");

        ImGui::Spacing();
        ImGui::TextDisabled("Catalog: 2026.11.23.11.50.55");
        ImGui::TextDisabled("END key = quit");
    }

    ImGui::End();
}

// ── Main ──────────────────────────────────────────────────────────────────────
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    // ── Init memory / attach ──────────────────────────────────────────────────
    // Retry every 2 s until the process is found or the user cancels.
    // ROB RUN may appear as "RobRun.exe" or "robrun.exe" depending on build;
    // Memory::init uses _wcsicmp so the check is case-insensitive.
    {
        static const wchar_t* CANDIDATES[] = {
            L"ROB RUN.exe",
            L"RobRun.exe",
            L"robrun.exe",
        };
        bool attached = false;
        while (!attached) {
            for (auto* name : CANDIDATES) {
                if (Memory::get().init(name)) { attached = true; break; }
            }
            if (attached) break;
            // Show non-blocking wait dialog with Cancel
            int r = MessageBoxW(nullptr,
                L"Waiting for ROB RUN.exe...\n\nMake sure the game is running, then click Retry.\nClick Cancel to exit.",
                L"Gaster_rr", MB_RETRYCANCEL | MB_ICONINFORMATION);
            if (r == IDCANCEL) return 1;
            // Small sleep before retrying
            Sleep(2000);
        }
    }

    // ── Catalog version check ─────────────────────────────────────────────────
    // We read the catalog version from memory at runtime if possible, or
    // rely on the hardcoded expected value. Any mismatch = degraded mode.
    bool version_ok = Resolver::get().init(CATALOG_VERSION_EXPECTED);
    if (!version_ok) {
        // Don't exit — enter degraded mode (read-only banner, no feature code runs)
    }

    // ── Load config ───────────────────────────────────────────────────────────
    Config::get().load("config/default.json"); // silent fail if not found — uses defaults

    // ── Find game window ──────────────────────────────────────────────────────
    // ROB RUN uses a space in its exe name; window title may vary — try known titles then Unity class
    HWND game_hwnd = FindWindowW(nullptr, L"ROB RUN");
    if (!game_hwnd) game_hwnd = FindWindowW(nullptr, L"RobRun");
    if (!game_hwnd) game_hwnd = FindWindowW(L"UnityWndClass", nullptr);
    // If still null, overlay creates in fullscreen position from primary monitor

    // ── Init overlay ──────────────────────────────────────────────────────────
    if (!Overlay::get().init(game_hwnd)) {
        MessageBoxW(nullptr, L"Failed to create overlay (D3D11 init error).",
                    L"Gaster_rr", MB_ICONERROR);
        return 1;
    }
    apply_dark_style(); // after ImGui context is created inside Overlay::init
    Overlay::get().set_stream_proof(Config::get().overlay.stream_proof);

    // ── Main loop ─────────────────────────────────────────────────────────────
    BattleState    bs{};
    PlayerData     local{};
    CameraData     cam{};
    std::vector<PlayerData>  players;
    std::vector<VehicleData> vehicles;
    std::vector<LootData>    loots;

    static ULONGLONG last_gom_tick = 0;
    static ULONGLONG last_entity_tick = 0;

    while (true) {
        // ── Menu toggle ───────────────────────────────────────────────────────
        static bool insert_prev = false;
        bool insert_now = (GetAsyncKeyState(Config::get().overlay.hotkey_menu) & 0x8000) != 0;
        if (insert_now && !insert_prev) {
            g_show_menu = !g_show_menu;
            // Toggle click-through: when menu is open, allow clicks on overlay
            LONG ex = GetWindowLongW(/* overlay hwnd */ FindWindowW(L"GasterOverlay_v1", nullptr),
                                      GWL_EXSTYLE);
            if (g_show_menu)
                SetWindowLongW(FindWindowW(L"GasterOverlay_v1", nullptr), GWL_EXSTYLE,
                               ex & ~WS_EX_TRANSPARENT);
            else
                SetWindowLongW(FindWindowW(L"GasterOverlay_v1", nullptr), GWL_EXSTYLE,
                               ex | WS_EX_TRANSPARENT);
        }
        insert_prev = insert_now;

        // ── GOM update (every 500 ms is enough — game model ptr is stable) ───
        ULONGLONG now = GetTickCount64();
        if (now - last_gom_tick > 500) {
            GOM::get().update(bs);
            last_gom_tick = now;
        }

        // ── Entity snapshot (every frame is fine — read-only RPM) ────────────
        if (now - last_entity_tick > 16) { // ~60 Hz cap
            if (bs.in_battle) {
                EntityReader::read_local_player(bs, local);
                players  = EntityReader::read_all_players(bs, local.entity_id);
                vehicles = EntityReader::read_all_vehicles(bs);
                EntityReader::read_camera(bs, cam);
                // Loot ESP: read all dropped bags, pre-sorted by distance
                if (Config::get().loot_esp.enabled)
                    loots = EntityReader::read_all_loots(bs, local.position);
                else
                    loots.clear();
            } else {
                players.clear();
                vehicles.clear();
                loots.clear();
                local  = {};
                cam    = {};
            }
            last_entity_tick = now;
        }

        // ── Sync overlay window to game ───────────────────────────────────────
        Overlay::get().sync_to_target();

        // ── Render ────────────────────────────────────────────────────────────
        if (!Overlay::get().begin_frame()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }

        // Version gate banner
        if (!version_ok) {
            auto* dl = ImGui::GetBackgroundDrawList();
            const char* msg = "[DEGRADED] Catalog version mismatch — all features disabled";
            ImVec2 ts = ImGui::CalcTextSize(msg);
            int sw = Overlay::get().width();
            dl->AddRectFilled({0, 0}, {(float)sw, ts.y + 8.f}, IM_COL32(180,0,0,220));
            dl->AddText({(sw - ts.x)*0.5f, 4.f}, IM_COL32_WHITE, msg);
        }

        if (version_ok && bs.in_battle && local.is_valid) {
            // Build view-projection matrix from camera
            Matrix4x4 vp;
            if (cam.is_valid) {
                vp = view_matrix_from_quat(cam.position, cam.rotation);

                esp_draw_players(players, local, cam, vp);
                esp_draw_vehicles(vehicles, local, vp);
                esp_draw_loots(loots, vp);
                radar_draw(players, vehicles, local, cam);
                aim_update(players, local, cam);
            }
        }

        // Status bar always drawn (shows active features + FPS)
        draw_status_bar(bs, local, Overlay::get().width());

        if (g_show_menu) draw_menu();

        Overlay::get().end_frame();

        // ── Exit condition ────────────────────────────────────────────────────
        if (GetAsyncKeyState(VK_END) & 0x8000) break;
        // Also exit if game closes
        if (!Memory::get().is_alive()) break;
    }

    aim_release_held();
    Config::get().save("config/default.json");
    Overlay::get().shutdown();
    return 0;
}
