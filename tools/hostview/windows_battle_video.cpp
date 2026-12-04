// SPDX-License-Identifier: GPL-2.0-or-later
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d9.h>
#include <d3dx9tex.h>
#include <SDL2/SDL_syswm.h>
#include "platform_win32.hpp"
#include "runtime_platform.hpp"
#include "windows_battle_video.hpp"

namespace srhd_awa::hostview {
namespace video = matrixgame::platform3g;
namespace {
struct DestroyChild {
    void operator()(std::remove_pointer_t<HWND>* child) const noexcept {
        if (IsWindow(child)) DestroyWindow(child);
    }
};

struct ReleaseCOM {
    void operator()(IUnknown* object) const noexcept { object->Release(); }
};
}

// Keep the D3D9 providers alive for Support() between battles. Their child
// window becomes visible only after the SDL renderer has relinquished output.
struct WindowsBattleVideo::State {
    explicit State(HWND parent, bool background)
        : child(CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_CLIPSIBLINGS,
                               0, 0, 1, 1, parent, nullptr, GetModuleHandleW(nullptr), nullptr)),
          api(Direct3DCreate9(D3D_SDK_VERSION)),
          window(child.get(), video::Win32Window::PresentationOwner::Embedded), background(background) {
        if (!child || !api) throw std::runtime_error("MatrixGame D3D9 initialization failed");
        if (background) {
            if (IsWindowVisible(parent) || GetForegroundWindow() == parent)
                throw std::runtime_error("background HostView window is visible or active");
            const auto ex_style = GetWindowLongPtrW(parent, GWL_EXSTYLE);
            SetLastError(ERROR_SUCCESS);
            if (!SetWindowLongPtrW(parent, GWL_EXSTYLE, ex_style | WS_EX_NOACTIVATE) && GetLastError())
                throw std::runtime_error("cannot disable background HostView window activation");
        }
        D3DPRESENT_PARAMETERS params{};
        params.Windowed = TRUE;
        params.SwapEffect = D3DSWAPEFFECT_DISCARD;
        params.BackBufferWidth = 1024;
        params.BackBufferHeight = 768;
        params.hDeviceWindow = child.get();
        auto actual = params;
        DWORD flags = D3DCREATE_SOFTWARE_VERTEXPROCESSING;
        if (background) flags |= D3DCREATE_NOWINDOWCHANGES;
        IDirect3DDevice9* raw{};
        auto result = api->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, parent, flags, &actual, &raw);
        auto version = video::D3D9Device::Version::Legacy;
        if (background && result == D3DERR_NOTAVAILABLE) {
            IDirect3D9Ex* extended{};
            video::CheckDeviceResult(Direct3DCreate9Ex(D3D_SDK_VERSION, &extended), "HostView Direct3DCreate9Ex");
            api.reset(extended);
            actual = params;
            result = extended->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, parent, flags, &actual, &raw);
            version = video::D3D9Device::Version::Extended;
        }
        video::CheckDeviceResult(result, "HostView D3D9 CreateDevice");
        device.reset(raw);
        provider = std::make_unique<video::D3D9Device>(raw, video::D3D9Device::PresentationAccess::Exclusive, version);
    }

    std::unique_ptr<std::remove_pointer_t<HWND>, DestroyChild> child;
    std::unique_ptr<IDirect3D9, ReleaseCOM> api;
    std::unique_ptr<IDirect3DDevice9, ReleaseCOM> device;
    video::Win32Window window;
    bool background;
    std::unique_ptr<video::D3D9Device> provider;
};

std::unique_ptr<WindowsBattleVideo> WindowsBattleVideo::Create(void* sdl_window) {
    SDL_SysWMinfo info{};
    SDL_VERSION(&info.version);
    if (!sdl_window || !SDL_GetWindowWMInfo(static_cast<SDL_Window*>(sdl_window), &info) ||
        info.subsystem != SDL_SYSWM_WINDOWS) return {};
    return std::unique_ptr<WindowsBattleVideo>(
        new WindowsBattleVideo(std::make_unique<State>(info.info.win.window,
            platform::runtime_platform::BackgroundWindow())));
}

WindowsBattleVideo::WindowsBattleVideo(std::unique_ptr<State> state) : state_(std::move(state)) {}
WindowsBattleVideo::~WindowsBattleVideo() = default;
void* WindowsBattleVideo::Module() const { return GetModuleHandleW(nullptr); }
video::Window& WindowsBattleVideo::Window() { return state_->window; }
video::Device& WindowsBattleVideo::Device() { return *state_->provider; }
void WindowsBattleVideo::Show(bool visible) {
    if (!state_->background) ShowWindow(state_->child.get(), visible ? SW_SHOWNOACTIVATE : SW_HIDE);
}

bool WindowsBattleVideo::CaptureFrame(const std::filesystem::path& path) const {
    IDirect3DSurface9* raw{};
    auto& device = *state_->device;
    if (FAILED(device.GetRenderTarget(0, &raw))) return false;
    const std::unique_ptr<IDirect3DSurface9, ReleaseCOM> target(raw);
    D3DSURFACE_DESC description{};
    if (FAILED(target->GetDesc(&description))) return false;
    if (FAILED(device.CreateOffscreenPlainSurface(description.Width, description.Height,
            description.Format, D3DPOOL_SYSTEMMEM, &raw, nullptr))) return false;
    const std::unique_ptr<IDirect3DSurface9, ReleaseCOM> readback(raw);
    if (FAILED(device.GetRenderTargetData(target.get(), readback.get()))) return false;
    auto temporary = path;
    temporary += L".tmp";
    if (FAILED(D3DXSaveSurfaceToFileW(temporary.c_str(), D3DXIFF_PNG, readback.get(),
                                     nullptr, nullptr))) return false;
    std::error_code error;
    std::filesystem::rename(temporary, path, error);
    return !error;
}
}
