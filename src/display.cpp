#include "display.h"
#include "config.h"
#include "log.h"
#include "patch.h"
#include "prompts.h"

#include <d3d9.h>
#include <dwmapi.h>
#include <stdio.h>
#include <string.h>
#include <utility>

namespace display {

namespace {

// MKKE.exe gets Direct3DCreate9Ex with GetProcAddress, and has a delay load
// import for it too.
const uint32_t IMPORT_GET_PROC_ADDRESS = 0x00C551B0;
const uint32_t DELAY_IMPORT_DIRECT3D_CREATE_9EX = 0x00E0A3F4;

// The engine's video settings and the function that applies them (resizes
// the viewport and resets the device, same thing it does when you change
// resolution in the menu).
const uint32_t ENGINE_FULLSCREEN = 0x00DE9B80;
const uint32_t ENGINE_WIDTH = 0x00DE9B78;
const uint32_t ENGINE_HEIGHT = 0x00DE9B7C;
const uint32_t ENGINE_APPLY_VIDEO = 0x00586730;

const int D3D9_GET_ADAPTER_COUNT = 4;
const int D3D9_GET_ADAPTER_MONITOR = 15;
const int D3D9_CREATE_DEVICE = 16;
const int D3D9EX_CREATE_DEVICE_EX = 20;
const int DEVICE_RESET = 16;
const int DEVICE_PRESENT = 17;
const int DEVICE_CLEAR = 43;
const int DEVICE_EX_RESET_EX = 132;

// posted to the game window, so mode changes happen there and not in the
// middle of whatever asked for them (the menu script)
const UINT WM_QOL_MODE = WM_APP + 0x51;
const UINT WM_QOL_MONITOR = WM_APP + 0x52;
const UINT WM_QOL_PLACE_FULLSCREEN = WM_APP + 0x53;
const UINT WM_QOL_CHECK_SHAPE = WM_APP + 0x54;

typedef FARPROC(WINAPI *GetProcAddressFn)(HMODULE, LPCSTR);
typedef IDirect3D9 *(WINAPI *Direct3DCreate9Fn)(UINT);
typedef HRESULT(WINAPI *Direct3DCreate9ExFn)(UINT, IDirect3D9Ex **);
typedef HRESULT(STDMETHODCALLTYPE *CreateDeviceFn)(IDirect3D9 *, UINT, D3DDEVTYPE, HWND, DWORD,
                                                   D3DPRESENT_PARAMETERS *, IDirect3DDevice9 **);
typedef HRESULT(STDMETHODCALLTYPE *CreateDeviceExFn)(IDirect3D9Ex *, UINT, D3DDEVTYPE, HWND, DWORD,
                                                     D3DPRESENT_PARAMETERS *, D3DDISPLAYMODEEX *,
                                                     IDirect3DDevice9Ex **);
typedef HRESULT(STDMETHODCALLTYPE *ResetFn)(IDirect3DDevice9 *, D3DPRESENT_PARAMETERS *);
typedef HRESULT(STDMETHODCALLTYPE *ResetExFn)(IDirect3DDevice9Ex *, D3DPRESENT_PARAMETERS *, D3DDISPLAYMODEEX *);

GetProcAddressFn real_get_proc_address;
CreateDeviceFn real_create_device;
CreateDeviceExFn real_create_device_ex;
ResetFn real_reset;
ResetExFn real_reset_ex;

config::DisplayMode mode;   // from the ini, then Alt+Enter and the Video menu
bool background_input;

HWND game_window;
WNDPROC game_window_proc;
UINT backbuffer_width, backbuffer_height;

// Exclusive fullscreen only works on the monitor the device was made for (the
// one the game started on). Picking it on another monitor keeps the game
// borderless there and starts it fullscreen there next time.
HMONITOR device_monitor;
bool fullscreen_next_launch;

int chosen_monitor = -1;           // -1 = the ini's
bool placed_on_chosen_monitor;
HMONITOR leaving_fullscreen_on;    // set while switching out of fullscreen

// What the window should look like. The window procedure holds it there
// when the game tries to move, resize or restyle it.
DWORD wanted_style;
RECT wanted_rect;

bool Windowing() { return mode != config::DISPLAY_FULLSCREEN; }
bool Borderless() { return mode == config::DISPLAY_BORDERLESS; }
UINT EngineWidth() { return *reinterpret_cast<UINT *>(ENGINE_WIDTH); }
UINT EngineHeight() { return *reinterpret_cast<UINT *>(ENGINE_HEIGHT); }

const char *ModeName(config::DisplayMode m)
{
    return m == config::DISPLAY_WINDOWED ? "windowed" : m == config::DISPLAY_FULLSCREEN ? "fullscreen" : "borderless";
}

// Monitor n (1 = first, Windows' order), the main one for 0 or if it's gone.
HMONITOR ChosenMonitor()
{
    struct Search {
        int wanted, seen;
        HMONITOR found;
        static BOOL CALLBACK Each(HMONITOR monitor, HDC, LPRECT, LPARAM data)
        {
            Search *s = reinterpret_cast<Search *>(data);
            if (++s->seen != s->wanted)
                return TRUE;
            s->found = monitor;
            return FALSE;
        }
    } search = {chosen_monitor >= 0 ? chosen_monitor : config::Get().monitor, 0, nullptr};
    if (search.wanted > 0)
        EnumDisplayMonitors(nullptr, nullptr, Search::Each, reinterpret_cast<LPARAM>(&search));
    if (search.found)
        return search.found;
    POINT origin = {0, 0};
    return MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY);
}

// The chosen monitor the first time, after that wherever the window is (so
// you can drag it over and switch).
HMONITOR TargetMonitor(HWND window)
{
    if (leaving_fullscreen_on)
        return leaving_fullscreen_on;   // a fullscreen window says it's at 0,0 wherever it is
    if (!placed_on_chosen_monitor || !window)
        return ChosenMonitor();
    return MonitorFromWindow(window, MONITOR_DEFAULTTOPRIMARY);
}

HMONITOR AdapterMonitor(IDirect3D9 *d3d, UINT adapter)
{
    typedef HMONITOR(STDMETHODCALLTYPE * Fn)(IDirect3D9 *, UINT);
    return reinterpret_cast<Fn>((*reinterpret_cast<void ***>(d3d))[D3D9_GET_ADAPTER_MONITOR])(d3d, adapter);
}

UINT AdapterFor(IDirect3D9 *d3d, HMONITOR monitor, UINT fallback)
{
    typedef UINT(STDMETHODCALLTYPE * CountFn)(IDirect3D9 *);
    UINT count = reinterpret_cast<CountFn>((*reinterpret_cast<void ***>(d3d))[D3D9_GET_ADAPTER_COUNT])(d3d);
    for (UINT i = 0; i < count; ++i)
        if (AdapterMonitor(d3d, i) == monitor)
            return i;
    return fallback;
}

// Direct3D 9 turns off the modern window frame on its window, that's why the
// title bar looked like Windows 7. Turn it back on (dark if Windows is).
void ModernFrame(HWND window)
{
    DWORD policy = DWMNCRP_ENABLED;
    DwmSetWindowAttribute(window, DWMWA_NCRENDERING_POLICY, &policy, sizeof(policy));
    DWORD light = 1, size = sizeof(light);
    if (RegGetValueA(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     "AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size) == ERROR_SUCCESS) {
        BOOL dark = light == 0;
        DwmSetWindowAttribute(window, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
    }
}

// Exclusive fullscreen on a monitor that isn't the main one leaves the window
// itself parked at 0,0, so the main monitor shows a frozen frame. Move it
// over the monitor the picture is on.
void PlaceFullscreenWindow(HWND window)
{
    if (Windowing() || !device_monitor || IsIconic(window))
        return;
    MONITORINFO info = {sizeof(info)};
    GetMonitorInfoA(device_monitor, &info);
    const RECT &r = info.rcMonitor;
    RECT now;
    GetWindowRect(window, &now);
    if (now.left != r.left || now.top != r.top)
        SetWindowPos(window, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
}

void ShapeWindow(HWND window, UINT width, UINT height);
void SwitchTo(config::DisplayMode next);
void MoveToMonitor(int monitor);

LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
    // Alt+Enter: borderless -> windowed -> fullscreen -> borderless
    if (message == WM_SYSKEYDOWN && wparam == VK_RETURN && (lparam & (1 << 29)) && !(lparam & (1 << 30))) {
        config::DisplayMode now = CurrentMode();
        SwitchTo(now == config::DISPLAY_BORDERLESS ? config::DISPLAY_WINDOWED
                 : now == config::DISPLAY_WINDOWED ? config::DISPLAY_FULLSCREEN
                                                   : config::DISPLAY_BORDERLESS);
        return 0;
    }
    if (message == WM_SYSCHAR && wparam == VK_RETURN)
        return 0;   // no ding
    if (message == WM_QOL_MODE) {
        if (static_cast<config::DisplayMode>(wparam) != CurrentMode())
            SwitchTo(static_cast<config::DisplayMode>(wparam));
        return 0;
    }
    if (message == WM_QOL_MONITOR) {
        MoveToMonitor(static_cast<int>(wparam));
        return 0;
    }
    if (message == WM_QOL_PLACE_FULLSCREEN || (message == WM_TIMER && wparam == WM_QOL_PLACE_FULLSCREEN)) {
        KillTimer(window, WM_QOL_PLACE_FULLSCREEN);
        PlaceFullscreenWindow(window);
        return 0;
    }
    if (message == WM_QOL_CHECK_SHAPE) {
        // something can resize the window right after we shape it, put it back
        RECT now;
        GetWindowRect(window, &now);
        if (Windowing() && !IsIconic(window) && !EqualRect(&now, &wanted_rect))
            SetWindowPos(window, nullptr, wanted_rect.left, wanted_rect.top, wanted_rect.right - wanted_rect.left,
                         wanted_rect.bottom - wanted_rect.top, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        return 0;
    }

    if (!Windowing()) {
        // Direct3D keeps moving a fullscreen window back to 0,0, keep it on
        // its monitor (but let minimizing and z-order changes through)
        if (message == WM_WINDOWPOSCHANGING && device_monitor && !IsIconic(window)) {
            WINDOWPOS *pos = reinterpret_cast<WINDOWPOS *>(lparam);
            if (pos->x > -32000 && !((pos->flags & SWP_NOMOVE) && (pos->flags & SWP_NOSIZE))) {
                MONITORINFO info = {sizeof(info)};
                GetMonitorInfoA(device_monitor, &info);
                pos->x = info.rcMonitor.left;
                pos->y = info.rcMonitor.top;
                pos->cx = info.rcMonitor.right - info.rcMonitor.left;
                pos->cy = info.rcMonitor.bottom - info.rcMonitor.top;
                pos->flags &= ~(SWP_NOMOVE | SWP_NOSIZE);
            }
        }
        // alt-tab out of exclusive fullscreen minimizes, coming back restores
        if (message == WM_ACTIVATEAPP && !wparam)
            ShowWindow(window, SW_MINIMIZE);
        else if (message == WM_ACTIVATEAPP && wparam && IsIconic(window))
            ShowWindow(window, SW_RESTORE);
        return CallWindowProcA(game_window_proc, window, message, wparam, lparam);
    }

    // The game only finds out it's in the background through this.
    if (message == WM_KILLFOCUS && background_input)
        return DefWindowProcA(window, message, wparam, lparam);

    if (!Borderless()) {
        // The game's window procedure is made for fullscreen and eats these,
        // the title bar used to disappear under the mouse and the buttons
        // did nothing. Let Windows have them.
        switch (message) {
        case WM_NCHITTEST:
        case WM_NCPAINT:
        case WM_NCACTIVATE:
        case WM_NCMOUSEMOVE:
        case WM_NCMOUSEHOVER:
        case WM_NCMOUSELEAVE:
        case WM_NCLBUTTONDOWN:
        case WM_NCLBUTTONUP:
        case WM_NCRBUTTONDOWN:
        case WM_NCRBUTTONUP:
        case WM_ENTERSIZEMOVE:
            return DefWindowProcA(window, message, wparam, lparam);
        case WM_NCLBUTTONDBLCLK:
            if (wparam != HTCAPTION)
                return DefWindowProcA(window, message, wparam, lparam);
            PostMessageA(window, WM_QOL_MODE, config::DISPLAY_BORDERLESS, 0);   // same as maximize
            return 0;
        case WM_SYSCOMMAND:
            switch (wparam & 0xFFF0) {
            case SC_MAXIMIZE:   // maximized is borderless
                PostMessageA(window, WM_QOL_MODE, config::DISPLAY_BORDERLESS, 0);
                return 0;
            case SC_MINIMIZE:
            case SC_RESTORE:
            case SC_MOVE:
            case SC_CLOSE:
                return DefWindowProcA(window, message, wparam, lparam);
            }
            break;
        }
    }

    // Keep the game rendering at its own resolution whatever size the window
    // is (Direct3D stretches it). Moving between monitors with different
    // scaling used to shrink the window and end in a D3D error.
    if (message == WM_SIZE && wparam != SIZE_MINIMIZED && EngineWidth() && EngineHeight())
        lparam = MAKELPARAM(EngineWidth(), EngineHeight());

    if (message == WM_STYLECHANGING && wparam == static_cast<WPARAM>(GWL_STYLE)) {
        reinterpret_cast<STYLESTRUCT *>(lparam)->styleNew = wanted_style;
    } else if (message == WM_WINDOWPOSCHANGING && !IsIconic(window) && reinterpret_cast<WINDOWPOS *>(lparam)->x > -32000) {
        WINDOWPOS *pos = reinterpret_cast<WINDOWPOS *>(lparam);
        int w = wanted_rect.right - wanted_rect.left, h = wanted_rect.bottom - wanted_rect.top;
        if (!(pos->flags & SWP_NOSIZE) || Borderless()) {
            pos->cx = w;
            pos->cy = h;
            pos->flags &= ~SWP_NOSIZE;
        }
        if (Borderless()) {
            pos->x = wanted_rect.left;
            pos->y = wanted_rect.top;
            pos->flags &= ~SWP_NOMOVE;
        } else if (!(pos->flags & SWP_NOMOVE)) {
            // windowed can go anywhere, as long as it stays on a screen
            MONITORINFO monitor = {sizeof(monitor)};
            RECT moved = {pos->x, pos->y, pos->x + w, pos->y + h};
            GetMonitorInfoA(MonitorFromRect(&moved, MONITOR_DEFAULTTONEAREST), &monitor);
            const RECT &work = monitor.rcWork;
            if (pos->x + w > work.right)
                pos->x = work.right - w;
            if (pos->y + h > work.bottom)
                pos->y = work.bottom - h;
            if (pos->x < work.left)
                pos->x = work.left;
            if (pos->y < work.top)
                pos->y = work.top;
        }
    } else if (message == WM_EXITSIZEMOVE && !Borderless()) {
        GetWindowRect(window, &wanted_rect);   // remember where you dragged it
    }
    return CallWindowProcA(game_window_proc, window, message, wparam, lparam);
}

void ShapeWindow(HWND window, UINT width, UINT height)
{
    if (!window)
        return;
    game_window = window;
    // Size it for the game's resolution, not whatever the engine last reset
    // to (that's the window's inside size, so it shrank a bit every time).
    if (EngineWidth() && EngineHeight()) {
        width = EngineWidth();
        height = EngineHeight();
    }
    backbuffer_width = width;
    backbuffer_height = height;
    bool first_time = !game_window_proc;
    if (first_time)
        game_window_proc = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrA(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(WindowProc)));
    if (!Windowing()) {
        placed_on_chosen_monitor = true;
        return;   // exclusive fullscreen, Direct3D has the window
    }

    MONITORINFO monitor = {sizeof(monitor)};
    GetMonitorInfoA(TargetMonitor(window), &monitor);
    placed_on_chosen_monitor = true;
    const RECT &screen = monitor.rcMonitor;
    const RECT &work = monitor.rcWork;
    LONG ex_style = GetWindowLongA(window, GWL_EXSTYLE) & ~WS_EX_TOPMOST;

    if (Borderless()) {
        wanted_style = WS_POPUP | WS_VISIBLE;
        wanted_rect = screen;
    } else {
        // The game's resolution inside the window, shrunk to fit if it's
        // as big as the screen.
        wanted_style = WS_OVERLAPPEDWINDOW | WS_VISIBLE;
        RECT frame = {0, 0, 0, 0};
        AdjustWindowRectEx(&frame, wanted_style, FALSE, ex_style);
        int border_w = frame.right - frame.left, border_h = frame.bottom - frame.top;
        int room_w = (work.right - work.left) - border_w, room_h = (work.bottom - work.top) - border_h;
        double scale = 1.0;
        if (width > static_cast<UINT>(room_w))
            scale = static_cast<double>(room_w) / width;
        if (height * scale > room_h)
            scale = static_cast<double>(room_h) / height;
        int w = static_cast<int>(width * scale) + border_w, h = static_cast<int>(height * scale) + border_h;
        wanted_rect.left = work.left + ((work.right - work.left) - w) / 2;
        wanted_rect.top = work.top + ((work.bottom - work.top) - h) / 2;
        wanted_rect.right = wanted_rect.left + w;
        wanted_rect.bottom = wanted_rect.top + h;
    }

    if (IsIconic(window))
        ShowWindow(window, SW_RESTORE);
    SetWindowLongA(window, GWL_STYLE, wanted_style);
    SetWindowLongA(window, GWL_EXSTYLE, ex_style);
    SetWindowPos(window, HWND_NOTOPMOST, wanted_rect.left, wanted_rect.top, wanted_rect.right - wanted_rect.left,
                 wanted_rect.bottom - wanted_rect.top, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    PostMessageA(window, WM_QOL_CHECK_SHAPE, 0, 0);
    ModernFrame(window);
    if (first_time) {
        // a window that was exclusive fullscreen doesn't come to the front on its own
        BringWindowToTop(window);
        SetForegroundWindow(window);
    }
}

void SwitchTo(config::DisplayMode next)
{
    fullscreen_next_launch = false;
    if (next == config::DISPLAY_FULLSCREEN && game_window && device_monitor &&
        MonitorFromWindow(game_window, MONITOR_DEFAULTTONEAREST) != device_monitor) {
        // not the monitor the game started on, fullscreen would jump back there
        fullscreen_next_launch = true;
        char text[16];
        sprintf_s(text, "%d", CurrentMonitor());
        WritePrivateProfileStringA("Display", "Monitor", text, config::IniPath());
        WritePrivateProfileStringA("Display", "Mode", "fullscreen", config::IniPath());
        if (mode != config::DISPLAY_BORDERLESS) {
            mode = config::DISPLAY_BORDERLESS;
            ShapeWindow(game_window, backbuffer_width, backbuffer_height);
        }
        return;
    }
    bool was_fullscreen = !Windowing();
    mode = next;
    WritePrivateProfileStringA("Display", "Mode", ModeName(next), config::IniPath());
    bool now_fullscreen = !Windowing();

    if (was_fullscreen == now_fullscreen) {
        // borderless <-> windowed, the device stays windowed, only the window changes
        ShapeWindow(game_window, backbuffer_width, backbuffer_height);
        return;
    }
    // To or from exclusive fullscreen the engine applies it (resizes the
    // viewport and resets the device, our Reset hook shapes the window).
    // Going to a window, shape it first so the engine's own moves get held
    // to it, and again after.
    if (was_fullscreen && placed_on_chosen_monitor)
        leaving_fullscreen_on = device_monitor;
    if (!now_fullscreen) {
        if (IsIconic(game_window))
            ShowWindow(game_window, SW_RESTORE);
        ShapeWindow(game_window, backbuffer_width, backbuffer_height);
    }
    typedef int(__cdecl * ApplyFn)();
    ApplyFn apply = reinterpret_cast<ApplyFn>(ENGINE_APPLY_VIDEO);
    volatile uint8_t &engine_fullscreen = *reinterpret_cast<volatile uint8_t *>(ENGINE_FULLSCREEN);
    if (now_fullscreen && engine_fullscreen) {
        // the engine still thinks it's fullscreen from startup, tell it
        // windowed first or it doesn't see a change
        engine_fullscreen = 0;
        apply();
    }
    engine_fullscreen = now_fullscreen ? 1 : 0;
    apply();
    if (!now_fullscreen)
        ShapeWindow(game_window, backbuffer_width, backbuffer_height);
    leaving_fullscreen_on = nullptr;
}

// Put the game on another monitor. Fullscreen comes along: real fullscreen
// on the monitor it started on, next launch anywhere else.
void MoveToMonitor(int monitor)
{
    chosen_monitor = monitor;
    char text[16];
    sprintf_s(text, "%d", monitor);
    WritePrivateProfileStringA("Display", "Monitor", text, config::IniPath());
    placed_on_chosen_monitor = false;
    bool wants_fullscreen = !Windowing() || fullscreen_next_launch;
    if (!Windowing())
        SwitchTo(config::DISPLAY_BORDERLESS);
    else
        ShapeWindow(game_window, backbuffer_width, backbuffer_height);
    if (wants_fullscreen)
        SwitchTo(config::DISPLAY_FULLSCREEN);
}

HWND WindowOf(HWND focus, const D3DPRESENT_PARAMETERS *parameters)
{
    if (parameters && parameters->hDeviceWindow)
        return parameters->hDeviceWindow;
    return focus ? focus : game_window;
}

// The game loads for a good while before it draws anything and doesn't paint
// its window meanwhile, so it showed up white. Put a black frame up instead.
void ShowBlack(IDirect3DDevice9 *device)
{
    typedef HRESULT(STDMETHODCALLTYPE * ClearFn)(IDirect3DDevice9 *, DWORD, const D3DRECT *, DWORD, D3DCOLOR, float, DWORD);
    typedef HRESULT(STDMETHODCALLTYPE * PresentFn)(IDirect3DDevice9 *, const RECT *, const RECT *, HWND, const RGNDATA *);
    void **vtable = *reinterpret_cast<void ***>(device);
    reinterpret_cast<ClearFn>(vtable[DEVICE_CLEAR])(device, 0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_XRGB(0, 0, 0), 1.0f, 0);
    reinterpret_cast<PresentFn>(vtable[DEVICE_PRESENT])(device, nullptr, nullptr, nullptr, nullptr);
}

void MakeWindowed(D3DPRESENT_PARAMETERS *parameters)
{
    if (!parameters || !Windowing())
        return;
    parameters->Windowed = TRUE;
    parameters->FullScreen_RefreshRateInHz = 0;
    if ((!parameters->BackBufferWidth || !parameters->BackBufferHeight) && EngineWidth() && EngineHeight()) {
        parameters->BackBufferWidth = EngineWidth();
        parameters->BackBufferHeight = EngineHeight();
    }
}

// last size a reset worked with, in case one fails
UINT good_width, good_height;

template <typename ResetCall>
HRESULT ResetWith(D3DPRESENT_PARAMETERS *parameters, ResetCall reset)
{
    MakeWindowed(parameters);
    HRESULT result = reset();
    if (result == D3DERR_INVALIDCALL && parameters && good_width && Windowing()) {
        // better than the game's "D3D Error" box
        Log("reset to %ux%u failed, using %ux%u", parameters->BackBufferWidth, parameters->BackBufferHeight,
            good_width, good_height);
        parameters->BackBufferWidth = good_width;
        parameters->BackBufferHeight = good_height;
        result = reset();
    }
    if (FAILED(result) || !parameters)
        return result;
    good_width = parameters->BackBufferWidth;
    good_height = parameters->BackBufferHeight;
    ShapeWindow(WindowOf(nullptr, parameters), parameters->BackBufferWidth, parameters->BackBufferHeight);
    if (!Windowing() && game_window && device_monitor) {
        // now, and again once Direct3D is done moving it back
        PlaceFullscreenWindow(game_window);
        PostMessageA(game_window, WM_QOL_PLACE_FULLSCREEN, 0, 0);
        SetTimer(game_window, WM_QOL_PLACE_FULLSCREEN, 500, nullptr);
    }
    return result;
}

HRESULT STDMETHODCALLTYPE Reset(IDirect3DDevice9 *device, D3DPRESENT_PARAMETERS *parameters)
{
    return ResetWith(parameters, [&] { return real_reset(device, parameters); });
}

HRESULT STDMETHODCALLTYPE ResetEx(IDirect3DDevice9Ex *device, D3DPRESENT_PARAMETERS *parameters,
                                  D3DDISPLAYMODEEX *display_mode)
{
    return ResetWith(parameters, [&] { return real_reset_ex(device, parameters, Windowing() ? nullptr : display_mode); });
}

void HookDevice(IDirect3DDevice9 *device, bool is_ex)
{
    prompts::HookDevice(device, is_ex);
    if (void *original = patch::ReplaceVtableEntry(device, DEVICE_RESET, reinterpret_cast<void *>(Reset)))
        real_reset = reinterpret_cast<ResetFn>(original);
    if (!is_ex)
        return;
    if (void *original = patch::ReplaceVtableEntry(device, DEVICE_EX_RESET_EX, reinterpret_cast<void *>(ResetEx)))
        real_reset_ex = reinterpret_cast<ResetExFn>(original);
}

// The device goes on the adapter of the monitor the game starts on, in every
// mode, so switching to fullscreen later happens on that monitor.
UINT ChooseAdapter(IDirect3D9 *d3d, UINT adapter, HWND window)
{
    adapter = AdapterFor(d3d, TargetMonitor(window), adapter);
    device_monitor = AdapterMonitor(d3d, adapter);
    return adapter;
}

void DeviceCreated(IDirect3DDevice9 *device, bool is_ex, HWND focus, const D3DPRESENT_PARAMETERS *parameters)
{
    HookDevice(device, is_ex);
    ShapeWindow(WindowOf(focus, parameters), parameters->BackBufferWidth, parameters->BackBufferHeight);
    ShowBlack(device);
}

HRESULT STDMETHODCALLTYPE CreateDevice(IDirect3D9 *d3d, UINT adapter, D3DDEVTYPE type, HWND focus, DWORD flags,
                                       D3DPRESENT_PARAMETERS *parameters, IDirect3DDevice9 **device)
{
    MakeWindowed(parameters);
    adapter = ChooseAdapter(d3d, adapter, focus);
    HRESULT result = real_create_device(d3d, adapter, type, focus, flags, parameters, device);
    if (SUCCEEDED(result) && device && *device)
        DeviceCreated(*device, false, focus, parameters);
    else
        Log("CreateDevice failed (%08lX)", static_cast<unsigned long>(result));
    return result;
}

HRESULT STDMETHODCALLTYPE CreateDeviceEx(IDirect3D9Ex *d3d, UINT adapter, D3DDEVTYPE type, HWND focus, DWORD flags,
                                         D3DPRESENT_PARAMETERS *parameters, D3DDISPLAYMODEEX *display_mode,
                                         IDirect3DDevice9Ex **device)
{
    MakeWindowed(parameters);
    adapter = ChooseAdapter(d3d, adapter, focus);
    HRESULT result = real_create_device_ex(d3d, adapter, type, focus, flags, parameters,
                                           Windowing() ? nullptr : display_mode, device);
    if (SUCCEEDED(result) && device && *device)
        DeviceCreated(*device, true, focus, parameters);
    else
        Log("CreateDeviceEx failed (%08lX)", static_cast<unsigned long>(result));
    return result;
}

void HookDirect3D(IDirect3D9 *d3d, bool is_ex)
{
    if (void *original = patch::ReplaceVtableEntry(d3d, D3D9_CREATE_DEVICE, reinterpret_cast<void *>(CreateDevice)))
        real_create_device = reinterpret_cast<CreateDeviceFn>(original);
    if (!is_ex)
        return;
    if (void *original = patch::ReplaceVtableEntry(d3d, D3D9EX_CREATE_DEVICE_EX, reinterpret_cast<void *>(CreateDeviceEx)))
        real_create_device_ex = reinterpret_cast<CreateDeviceExFn>(original);
}

HMODULE D3D9() { return LoadLibraryA("d3d9.dll"); }   // already loaded by then

IDirect3D9 *WINAPI Direct3DCreate9Hook(UINT sdk)
{
    Direct3DCreate9Fn real = reinterpret_cast<Direct3DCreate9Fn>(real_get_proc_address(D3D9(), "Direct3DCreate9"));
    IDirect3D9 *d3d = real ? real(sdk) : nullptr;
    if (d3d)
        HookDirect3D(d3d, false);
    return d3d;
}

HRESULT WINAPI Direct3DCreate9ExHook(UINT sdk, IDirect3D9Ex **out)
{
    Direct3DCreate9ExFn real = reinterpret_cast<Direct3DCreate9ExFn>(real_get_proc_address(D3D9(), "Direct3DCreate9Ex"));
    if (!real)
        return E_FAIL;
    HRESULT result = real(sdk, out);
    if (SUCCEEDED(result) && out && *out)
        HookDirect3D(*out, true);
    return result;
}

FARPROC WINAPI GetProcAddressHook(HMODULE module, LPCSTR name)
{
    if (reinterpret_cast<uintptr_t>(name) > 0xFFFF) {   // not an ordinal
        if (strcmp(name, "Direct3DCreate9Ex") == 0)
            return reinterpret_cast<FARPROC>(Direct3DCreate9ExHook);
        if (strcmp(name, "Direct3DCreate9") == 0)
            return reinterpret_cast<FARPROC>(Direct3DCreate9Hook);
    }
    return real_get_proc_address(module, name);
}

}  // namespace

config::DisplayMode CurrentMode() { return fullscreen_next_launch ? config::DISPLAY_FULLSCREEN : mode; }
bool FullscreenNextLaunch() { return fullscreen_next_launch; }

void RequestMode(config::DisplayMode next)
{
    if (game_window)
        PostMessageA(game_window, WM_QOL_MODE, static_cast<WPARAM>(next), 0);
}

int MonitorCount() { return GetSystemMetrics(SM_CMONITORS); }

int CurrentMonitor()
{
    HMONITOR here = !Windowing() && device_monitor ? device_monitor
                    : game_window                  ? MonitorFromWindow(game_window, MONITOR_DEFAULTTOPRIMARY)
                                                   : ChosenMonitor();
    std::pair<HMONITOR, int> search(here, 0);
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR monitor, HDC, LPRECT, LPARAM data) -> BOOL {
            auto *s = reinterpret_cast<std::pair<HMONITOR, int> *>(data);
            ++s->second;
            return monitor != s->first;
        },
        reinterpret_cast<LPARAM>(&search));
    return search.second > 0 ? search.second : 1;
}

void RequestMonitor(int monitor)
{
    if (game_window)
        PostMessageA(game_window, WM_QOL_MONITOR, static_cast<WPARAM>(monitor), 0);
}

bool BackgroundInput() { return background_input; }

void SetBackgroundInput(bool on)
{
    background_input = on;
    WritePrivateProfileStringA("Controllers", "BackgroundInput", on ? "1" : "0", config::IniPath());
}

bool GameHasFocus() { return !game_window || GetForegroundWindow() == game_window; }

bool Install()
{
    mode = config::Get().display;
    background_input = config::Get().background_input;

    // sharp on scaled displays, and real pixel sizes on every monitor
    if (config::Get().dpi_aware) {
        typedef BOOL(WINAPI * SetContextFn)(HANDLE);
        SetContextFn set = reinterpret_cast<SetContextFn>(
            GetProcAddress(GetModuleHandleA("user32.dll"), "SetProcessDpiAwarenessContext"));
        if (set)
            set(reinterpret_cast<HANDLE>(-4));   // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
    }

    real_get_proc_address = reinterpret_cast<GetProcAddressFn>(
        patch::ReplacePointer(IMPORT_GET_PROC_ADDRESS, reinterpret_cast<void *>(GetProcAddressHook)));
    patch::ReplacePointer(DELAY_IMPORT_DIRECT3D_CREATE_9EX, reinterpret_cast<void *>(Direct3DCreate9ExHook));
    return real_get_proc_address != nullptr;
}

}  // namespace display
