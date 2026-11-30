#include "overlay.h"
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

// Forward-declare ImGui win32 message handler
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

static LRESULT CALLBACK OverlayWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp)) return 0;
    switch (msg) {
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

    // Stream-proof: exclude from screen capture by default
    SetWindowDisplayAffinity(hwnd_overlay_, WDA_EXCLUDEFROMCAPTURE);
    stream_proof_ = true;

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

bool Overlay::resize_swapchain(int w, int h) {
    if (!swapchain_) return false;
    if (rtv_) { rtv_->Release(); rtv_ = nullptr; }

    HRESULT hr = swapchain_->ResizeBuffers(0, (UINT)w, (UINT)h,
                                            DXGI_FORMAT_UNKNOWN, 0);
    if (FAILED(hr)) { device_lost_ = true; return false; }

    ID3D11Texture2D* back_buf = nullptr;
    swapchain_->GetBuffer(0, IID_PPV_ARGS(&back_buf));
    if (!back_buf) return false;
    device_->CreateRenderTargetView(back_buf, nullptr, &rtv_);
    back_buf->Release();
    return rtv_ != nullptr;
}

void Overlay::sync_to_target() {
    if (!hwnd_target_) return;
    RECT rc{};
    if (!GetClientRect(hwnd_target_, &rc)) return;
    POINT origin{};
    ClientToScreen(hwnd_target_, &origin);
    OffsetRect(&rc, origin.x, origin.y);

    int nw = rc.right  - rc.left;
    int nh = rc.bottom - rc.top;

    SetWindowPos(hwnd_overlay_, HWND_TOPMOST,
                 rc.left, rc.top, nw, nh,
                 SWP_NOACTIVATE);

    if (nw != width_ || nh != height_) {
        width_  = nw;
        height_ = nh;
        resize_swapchain(nw, nh);
    }
}

bool Overlay::begin_frame() {
    if (!device_) return false;

    // Pump ALL pending messages — not just those for hwnd_overlay_.
    // Some layered-window WM_ arrive on the thread queue with hwnd == nullptr;
    // filtering to hwnd_overlay_ misses them and can freeze the overlay.
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) return false;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    // Handle device loss
    if (device_lost_) {
        ImGui_ImplDX11_InvalidateDeviceObjects();
        release_device();
        if (!create_device()) return false;
        ImGui_ImplDX11_CreateDeviceObjects();
        device_lost_ = false;
    }

    // Keep overlay above game window
    SetWindowPos(hwnd_overlay_, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    return true;
}

void Overlay::end_frame() {
    ImGui::Render();

    // Alpha=0 background → DWM sees fully transparent where we don't draw
    float clear[4] = {0.f, 0.f, 0.f, 0.f};
    context_->OMSetRenderTargets(1, &rtv_, nullptr);
    context_->ClearRenderTargetView(rtv_, clear);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

    HRESULT hr = swapchain_->Present(0, 0);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
        device_lost_ = true;
    }
}

bool Overlay::is_active() const {
    HWND fg = GetForegroundWindow();
    if (fg == hwnd_overlay_) return true;
    if (hwnd_target_ && fg == hwnd_target_) return true;
    // If game window not found at init, check by class name as fallback
    if (!hwnd_target_) {
        HWND game = FindWindowW(L"UnityWndClass", nullptr);
        if (game && fg == game) return true;
        // No target found at all — allow aim so user can test
        return true;
    }
    return false;
}

void Overlay::set_stream_proof(bool on) {
    if (stream_proof_ == on) return;
    stream_proof_ = on;
    DWORD aff = on ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE;
    SetWindowDisplayAffinity(hwnd_overlay_, aff);
}
