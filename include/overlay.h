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

    // True when the overlay or the game itself owns the foreground. Gates
    // SendInput, so it must be false whenever the user is in another app.
    bool is_active() const;

    // Excludes the window from screen capture. False = the OS refused
    // (needs Win10 2004+), in which case the overlay IS capturable.
    bool set_stream_proof(bool on);
    bool stream_proof() const { return stream_proof_; }

    // Set once WM_QUIT arrives; the main loop should exit rather than retry.
    bool quit_requested() const { return quit_requested_; }

    bool ready() const { return device_ != nullptr; }
    bool device_lost() const { return device_lost_; }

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

    bool stream_proof_   = false;
    bool device_lost_    = false;
    bool quit_requested_ = false;
};
