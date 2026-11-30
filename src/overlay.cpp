#include "overlay.h"
#include "memory.h"   // pid() for the foreground check
#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>
#include <dwmapi.h>
#include <stdexcept>
#include <cstring>

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

static constexpr wchar_t WNDCLASS_NAME[] = L"GasterOverlay_v1";

// IDC_ARROW is an integer resource id that MAKEINTRESOURCE casts to a pointer,
// so it picks up the ANSI charset here and won't bind to LoadCursorW. The
// charset is meaningless for an integer id, hence the cast.
static HCURSOR arrow_cursor() {
    return LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
}

// Forward-declare ImGui win32 message handler
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

static LRESULT CALLBACK OverlayWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp)) return 0;
    switch (msg) {
        // We cover the whole screen, so if this window claims no cursor the
        // pointer keeps whatever shape it last had — including someone else's
        // wait spinner, forever. Claim the arrow on every hit-test.
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                SetCursor(arrow_cursor());
                return TRUE;
            }
            break;
        case WM_DESTROY: PostQuitMessage(0); return 0;
        default: break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

Overlay& Overlay::get() {
    static Overlay inst;
    return inst;
}

bool Overlay::init(HWND target_hwnd) {
    hwnd_target_ = target_hwnd;
    if (!create_window(target_hwnd)) return false;
    if (!create_device())            return false;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;

    ImGui::StyleColorsDark();
    ImGui_ImplWin32_Init(hwnd_overlay_);
    ImGui_ImplDX11_Init(device_, context_);

    // Load default font
    io.Fonts->AddFontDefault();
    io.FontGlobalScale = 1.0f;

    return true;
}

void Overlay::shutdown() {
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    if (ImGui::GetCurrentContext()) ImGui::DestroyContext();

    release_device();

    if (hwnd_overlay_) {
        DestroyWindow(hwnd_overlay_);
        hwnd_overlay_ = nullptr;
    }
    UnregisterClassW(WNDCLASS_NAME, GetModuleHandleW(nullptr));
}

bool Overlay::create_window(HWND target) {
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = OverlayWndProc;
    wc.hInstance     = GetModuleHandleW(nullptr);
    wc.lpszClassName = WNDCLASS_NAME;
    wc.hCursor       = arrow_cursor(); // see WM_SETCURSOR above
    RegisterClassExW(&wc); // may fail if already registered — that's fine

    // Get target window rect for initial position/size
    RECT rc{};
    if (target && GetClientRect(target, &rc)) {
        POINT origin{};
        ClientToScreen(target, &origin);
        OffsetRect(&rc, origin.x, origin.y);
    } else {
        // Fallback: primary monitor full resolution
        rc.right  = GetSystemMetrics(SM_CXSCREEN);
        rc.bottom = GetSystemMetrics(SM_CYSCREEN);
    }
    width_  = rc.right  - rc.left;
    height_ = rc.bottom - rc.top;

    // DPI awareness
    HMONITOR hmon = MonitorFromRect(&rc, MONITOR_DEFAULTTONEAREST);
    monitor_ = hmon;
    UINT dpi = 96;
    using GetDpiForMonitorFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    static auto fn = reinterpret_cast<GetDpiForMonitorFn>(
        GetProcAddress(GetModuleHandleW(L"shcore.dll"), "GetDpiForMonitor"));
    if (fn) { UINT x, y; fn(hmon, 0, &x, &y); dpi = x; }
    dpi_scale_ = static_cast<float>(dpi) / 96.f;

    // WS_EX_LAYERED is required for DWM alpha compositing.
    // WS_EX_TRANSPARENT = click-through (toggled when menu opens).
    // WS_EX_NOACTIVATE  = never steals focus from the game.
    DWORD ex_style = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_NOACTIVATE;
    DWORD style    = WS_POPUP;

    hwnd_overlay_ = CreateWindowExW(
        ex_style, WNDCLASS_NAME, L"",
        style,
        rc.left, rc.top, width_, height_,
        nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!hwnd_overlay_) return false;

    // ── Transparency via DWM alpha compositing ────────────────────────────────
    // We DO NOT use SetLayeredWindowAttributes here.
    // LWA_ALPHA=0 would erase the window entirely.
    // LWA_COLORKEY would punch holes through any ImGui pixel that hits the keycolor.
    //
    // Instead we rely on:
    //   1. DwmExtendFrameIntoClientArea({-1,-1,-1,-1}) → DWM owns the entire client
    //      area and will alpha-blend our D3D11 output using its alpha channel.
    //   2. D3D11 clear color {0,0,0,0} (alpha=0) → transparent background.
    //   3. ImGui draws with alpha=1 → opaque UI elements on a see-through bg.
    //
    // This is the correct path for a D3D11 layered overlay. No colorkey needed.
    //
    // We still call SetLayeredWindowAttributes with LWA_ALPHA=255 so Windows
    // accepts the layered style without blanking the window, then DWM takes over.
    SetLayeredWindowAttributes(hwnd_overlay_, 0, 255, LWA_ALPHA);

    // Let DWM composite our alpha channel across the full client area
    MARGINS m{-1,-1,-1,-1};
    DwmExtendFrameIntoClientArea(hwnd_overlay_, &m);

    // Disable DWM NC rendering so it doesn't add its own chrome
    DWMNCRENDERINGPOLICY ncrp = DWMNCRP_DISABLED;
    DwmSetWindowAttribute(hwnd_overlay_, DWMWA_NCRENDERING_POLICY, &ncrp, sizeof(ncrp));

    // capture-excluded by default; may be refused on older Win10
    stream_proof_ = SetWindowDisplayAffinity(hwnd_overlay_, WDA_EXCLUDEFROMCAPTURE) != 0;

    ShowWindow(hwnd_overlay_, SW_SHOW);
    UpdateWindow(hwnd_overlay_);
    return true;
}

bool Overlay::create_device() {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount        = 2;
    sd.BufferDesc.Width   = static_cast<UINT>(width_);
    sd.BufferDesc.Height  = static_cast<UINT>(height_);
    // R8G8B8A8_UNORM — alpha channel is used by DWM for compositing
    sd.BufferDesc.Format  = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator   = 0;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags              = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage        = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow       = hwnd_overlay_;
    sd.SampleDesc.Count   = 1;
    sd.Windowed           = TRUE;
    // DISCARD is fine here; FLIP_DISCARD requires DXGI 1.4 and complicates DWM
    sd.SwapEffect         = DXGI_SWAP_EFFECT_DISCARD;

    D3D_FEATURE_LEVEL feature_level;
    D3D_FEATURE_LEVEL feature_levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
        0, feature_levels, 2, D3D11_SDK_VERSION,
        &sd, &swapchain_, &device_, &feature_level, &context_);
    if (FAILED(hr)) return false;

    // Create RTV
    ID3D11Texture2D* back_buf = nullptr;
    swapchain_->GetBuffer(0, IID_PPV_ARGS(&back_buf));
    if (!back_buf) { release_device(); return false; }
    device_->CreateRenderTargetView(back_buf, nullptr, &rtv_);
    back_buf->Release();
    return rtv_ != nullptr;
}

void Overlay::release_device() {
    if (rtv_)      { rtv_->Release();      rtv_      = nullptr; }
    if (swapchain_){ swapchain_->Release(); swapchain_= nullptr; }
    if (context_)  { context_->Release();  context_  = nullptr; }
    if (device_)   { device_->Release();   device_   = nullptr; }
}

// Any failure here leaves rtv_ null, so flag the device lost and let
// begin_frame rebuild it. Returning false without the flag used to leave
// end_frame rendering into a null target.
bool Overlay::resize_swapchain(int w, int h) {
    if (!swapchain_ || !device_) { device_lost_ = true; return false; }
    if (w <= 0 || h <= 0) return false;

    if (rtv_) { rtv_->Release(); rtv_ = nullptr; }

    HRESULT hr = swapchain_->ResizeBuffers(0, (UINT)w, (UINT)h, DXGI_FORMAT_UNKNOWN, 0);
    if (FAILED(hr)) { device_lost_ = true; return false; }

    ID3D11Texture2D* back_buf = nullptr;
    if (FAILED(swapchain_->GetBuffer(0, IID_PPV_ARGS(&back_buf))) || !back_buf) {
        device_lost_ = true;
        return false;
    }
    hr = device_->CreateRenderTargetView(back_buf, nullptr, &rtv_);
    back_buf->Release();
    if (FAILED(hr) || !rtv_) { device_lost_ = true; return false; }
    return true;
}

void Overlay::sync_to_target() {
    if (!hwnd_overlay_) return;
    if (!hwnd_target_) return;

    // Minimised game reports a 0x0 client rect. Following it would resize us to
    // nothing and make every projection divide by zero, so just hold position.
    if (IsIconic(hwnd_target_)) return;

    RECT rc{};
    if (!GetClientRect(hwnd_target_, &rc)) return;
    POINT origin{};
    ClientToScreen(hwnd_target_, &origin);
    OffsetRect(&rc, origin.x, origin.y);

    int nw = rc.right  - rc.left;
    int nh = rc.bottom - rc.top;
    if (nw <= 0 || nh <= 0) return;

    SetWindowPos(hwnd_overlay_, HWND_TOPMOST, rc.left, rc.top, nw, nh, SWP_NOACTIVATE);

    if (nw != width_ || nh != height_) {
        width_  = nw;
        height_ = nh;
        resize_swapchain(nw, nh);
    }
}

bool Overlay::begin_frame() {
    if (!device_) return false;

    // Pump everything on the thread queue, not just hwnd_overlay_: some
    // layered-window messages arrive with a null hwnd and filtering on our
    // window drops them, which stalls the overlay.
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) {
            // Tell the caller to shut down. Returning false alone just made it
            // sleep and retry forever.
            quit_requested_ = true;
            return false;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (device_lost_) {
        ImGui_ImplDX11_InvalidateDeviceObjects();
        release_device();
        if (!create_device()) return false; // stays lost, retried next frame
        ImGui_ImplDX11_CreateDeviceObjects();
        device_lost_ = false;
    }

    // a failed resize can leave us without a target even when the device is fine
    if (!rtv_ && !resize_swapchain(width_, height_)) return false;

    SetWindowPos(hwnd_overlay_, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    return true;
}

void Overlay::end_frame() {
    ImGui::Render();

    // begin_frame can hand back a live device with a dead rtv_ if a resize
    // failed mid-frame; clearing a null view is a crash, so bail and let the
    // next begin_frame rebuild.
    if (!context_ || !rtv_ || !swapchain_) {
        device_lost_ = true;
        return;
    }

    float clear[4] = {0.f, 0.f, 0.f, 0.f}; // alpha 0 -> DWM shows through
    context_->OMSetRenderTargets(1, &rtv_, nullptr);
    context_->ClearRenderTargetView(rtv_, clear);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

    HRESULT hr = swapchain_->Present(0, 0);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
        device_lost_ = true;
    }
}

// Gates SendInput. The old version returned true when no game window was found,
// which meant the aimbot would move the mouse while the user was alt-tabbed in
// a browser. Match on the game's PID instead: it survives the window being
// recreated and it is never true for some unrelated app.
bool Overlay::is_active() const {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    if (fg == hwnd_overlay_) return true;
    if (hwnd_target_ && fg == hwnd_target_) return true;

    DWORD game_pid = Memory::get().pid();
    if (!game_pid) return false; // not attached, nothing to aim at

    DWORD fg_pid = 0;
    GetWindowThreadProcessId(fg, &fg_pid);
    return fg_pid == game_pid;
}

// WDA_EXCLUDEFROMCAPTURE needs Win10 2004+. If it is refused, say so rather
// than leaving the flag set and letting the user believe they are hidden.
bool Overlay::set_stream_proof(bool on) {
    if (!hwnd_overlay_) return false;
    DWORD aff = on ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE;
    if (!SetWindowDisplayAffinity(hwnd_overlay_, aff)) {
        if (on) stream_proof_ = false;
        return false;
    }
    stream_proof_ = on;
    return true;
}
