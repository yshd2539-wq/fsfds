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

    // Load default font at DPI-aware size
    float font_size = 14.0f * dpi_scale_;
    io.Fonts->AddFontDefault();
    io.FontGlobalScale = 1.0f;
    (void)font_size;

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
        // Fallback: primary monitor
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

    DWORD ex_style = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_NOACTIVATE;
    DWORD style    = WS_POPUP;

    hwnd_overlay_ = CreateWindowExW(
        ex_style, WNDCLASS_NAME, L"",
        style,
        rc.left, rc.top, width_, height_,
        nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!hwnd_overlay_) return false;

    // Transparent layered: colorkey alpha=0 (fully transparent background)
    SetLayeredWindowAttributes(hwnd_overlay_, 0, 0, LWA_ALPHA);

    // DWM: extend frame, no rounded corners (Windows 11)
    MARGINS m{-1,-1,-1,-1};
    DwmExtendFrameIntoClientArea(hwnd_overlay_, &m);
    DWMNCRENDERINGPOLICY ncrp = DWMNCRP_DISABLED;
    DwmSetWindowAttribute(hwnd_overlay_, DWMWA_NCRENDERING_POLICY, &ncrp, sizeof(ncrp));

    // Stream-proof initial state: exclude from capture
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
    sd.BufferDesc.Format  = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator   = 0;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags              = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage        = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow       = hwnd_overlay_;
    sd.SampleDesc.Count   = 1;
    sd.Windowed           = TRUE;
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

    // Pump overlay messages (non-blocking)
    MSG msg{};
    while (PeekMessageW(&msg, hwnd_overlay_, 0, 0, PM_REMOVE)) {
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
    return fg == hwnd_target_ || fg == hwnd_overlay_;
}

void Overlay::set_stream_proof(bool on) {
    if (stream_proof_ == on) return;
    stream_proof_ = on;
    DWORD aff = on ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE;
    SetWindowDisplayAffinity(hwnd_overlay_, aff);
}
