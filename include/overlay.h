#pragma once
#include <d3d11.h>
#include <dxgi.h>
#include <windows.h>
#include "gaster_math.h"

// EAC vector: own overlay window, D3D11 swapchain — not injected into game process.
// Window class and capture behaviour are distinct from the game window.

class Overlay {
public:
    static Overlay& get();

    // Init: create transparent layered click-through window + D3D11 device
    bool init(HWND target_hwnd);
    void shutdown();

    // Call at top of each frame; handles device-loss recreation
    bool begin_frame();
    void end_frame();

    // Resize to match target window; call when WM_SIZE or target changes
    void sync_to_target();

    // Screen dimensions (updated each frame)
    int width()  const { return width_; }
    int height() const { return height_; }

    // Returns true if overlay window is foreground (or target is)
    bool is_active() const;

    // Stream-proof: window not captured by screen-capture APIs
    void set_stream_proof(bool on);

    bool ready() const { return device_ != nullptr; }

    // Expose overlay HWND so callers can toggle WS_EX_TRANSPARENT on menu open
    HWND hwnd() const { return hwnd_overlay_; }

private:
    Overlay() = default;
    ~Overlay() { shutdown(); }
    Overlay(const Overlay&) = delete;
    Overlay& operator=(const Overlay&) = delete;

    bool create_window(HWND target);
    bool create_device();
    void release_device();
    bool resize_swapchain(int w, int h);

    HWND    hwnd_overlay_  = nullptr;
    HWND    hwnd_target_   = nullptr;
    HMONITOR monitor_      = nullptr;

    ID3D11Device*           device_       = nullptr;
    ID3D11DeviceContext*    context_      = nullptr;
    IDXGISwapChain*         swapchain_    = nullptr;
    ID3D11RenderTargetView* rtv_          = nullptr;

    int width_  = 1920;
    int height_ = 1080;
    float dpi_scale_ = 1.0f;

    bool stream_proof_ = false;
    bool device_lost_  = false;
};
