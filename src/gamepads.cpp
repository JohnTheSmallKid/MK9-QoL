#include "gamepads.h"
#include "config.h"
#include "display.h"
#include "patch.h"
#include "prompts.h"

#include <SDL3/SDL.h>
#include <xinput.h>
#include <stdio.h>
#include <string.h>

namespace gamepads {

namespace {

// MKKE.exe's import slots
const uint32_t IMPORT_XINPUT_GET_STATE = 0x00C55820;
const uint32_t IMPORT_XINPUT_SET_STATE = 0x00C5581C;
const uint32_t IMPORT_DIRECTINPUT8_CREATE = 0x00C55028;

const int SLOTS = 4;   // XInput's four controllers

SDL_Gamepad *slots[SLOTS];
SDL_JoystickID slot_ids[SLOTS];
DWORD packet[SLOTS];
bool sdl_ready;
bool sdl_failed;
DWORD last_update;
CRITICAL_SECTION lock;

bool SdlAvailable()
{
    // SDL3.dll is delay loaded, only touch it if it's there
    static int available = -1;
    if (available < 0)
        available = LoadLibraryA("SDL3.dll") != nullptr ? 1 : 0;
    return available == 1;
}

void OpenPad(SDL_JoystickID id)
{
    for (int i = 0; i < SLOTS; ++i)
        if (slots[i] && slot_ids[i] == id)
            return;
    for (int i = 0; i < SLOTS; ++i) {
        if (!slots[i]) {
            slots[i] = SDL_OpenGamepad(id);
            slot_ids[i] = id;
            return;
        }
    }
}

void ClosePad(SDL_JoystickID id)
{
    for (int i = 0; i < SLOTS; ++i) {
        if (slots[i] && slot_ids[i] == id) {
            SDL_CloseGamepad(slots[i]);
            slots[i] = nullptr;
        }
    }
}

void ReportFirstController();

// Starts SDL the first time the game asks, then keeps it up to date (every
// few milliseconds at most, the game asks for every slot every frame).
void Update()
{
    if (sdl_failed)
        return;
    if (!sdl_ready) {
        if (!SdlAvailable()) {
            sdl_failed = true;
            return;
        }
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
        if (!SDL_Init(SDL_INIT_GAMEPAD)) {
            sdl_failed = true;
            return;
        }
        int count = 0;
        SDL_JoystickID *ids = SDL_GetGamepads(&count);
        for (int i = 0; ids && i < count; ++i)
            OpenPad(ids[i]);
        SDL_free(ids);
        sdl_ready = true;
        ReportFirstController();
    }

    DWORD now = GetTickCount();
    if (now - last_update < 4)
        return;
    last_update = now;

    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_GAMEPAD_ADDED)
            OpenPad(event.gdevice.which);
        else if (event.type == SDL_EVENT_GAMEPAD_REMOVED)
            ClosePad(event.gdevice.which);
        if (event.type == SDL_EVENT_GAMEPAD_ADDED || event.type == SDL_EVENT_GAMEPAD_REMOVED)
            ReportFirstController();
    }
    SDL_UpdateGamepads();
}

// tell the prompts when the first controller changes kind
int first_was_playstation = -1;

void ReportFirstController()
{
    bool playstation = false;
    for (int i = 0; i < SLOTS; ++i) {
        if (slots[i]) {
            SDL_GamepadType type = SDL_GetGamepadType(slots[i]);
            playstation = type == SDL_GAMEPAD_TYPE_PS3 || type == SDL_GAMEPAD_TYPE_PS4 ||
                          type == SDL_GAMEPAD_TYPE_PS5;
            break;
        }
    }
    if (static_cast<int>(playstation) != first_was_playstation) {
        first_was_playstation = playstation;
        prompts::ControllerChanged(playstation);
    }
}

SHORT StickY(Sint16 value)
{
    // SDL has down as positive, XInput has up
    return value == -32768 ? 32767 : static_cast<SHORT>(-value);
}

BYTE Trigger(Sint16 value)
{
    return value <= 0 ? 0 : static_cast<BYTE>(value * 255 / 32767);
}

// For testing without a controller. With FakePad=1 under [Debug] in the ini,
// put a button name (up, down, left, right, a, b, x, y, start, back) in
// mk9_qol_fakepad.txt next to MKKE.exe and controller 1 presses it.
WORD FakeButtons()
{
    static DWORD next_check, held_until;
    static WORD held;
    if (!config::Get().fake_pad)
        return 0;
    DWORD now = GetTickCount();
    if (static_cast<int>(now - next_check) >= 0) {
        next_check = now + 100;
        char path[MAX_PATH];
        GetModuleFileNameA(nullptr, path, MAX_PATH);
        char *slash = strrchr(path, '\\');
        if (slash)
            strcpy_s(slash + 1, path + MAX_PATH - (slash + 1), "mk9_qol_fakepad.txt");
        FILE *f = nullptr;
        if (fopen_s(&f, path, "r") == 0 && f) {
            char name[32] = {};
            fgets(name, sizeof(name), f);
            fclose(f);
            DeleteFileA(path);
            static const struct {
                const char *name;
                WORD bit;
            } names[] = {{"up", XINPUT_GAMEPAD_DPAD_UP},     {"down", XINPUT_GAMEPAD_DPAD_DOWN},
                         {"left", XINPUT_GAMEPAD_DPAD_LEFT}, {"right", XINPUT_GAMEPAD_DPAD_RIGHT},
                         {"a", XINPUT_GAMEPAD_A},            {"b", XINPUT_GAMEPAD_B},
                         {"x", XINPUT_GAMEPAD_X},            {"y", XINPUT_GAMEPAD_Y},
                         {"start", XINPUT_GAMEPAD_START},    {"back", XINPUT_GAMEPAD_BACK}};
            held = 0;
            for (const auto &n : names)
                if (_strnicmp(name, n.name, strlen(n.name)) == 0)
                    held = n.bit;
            held_until = now + 150;
        }
    }
    return static_cast<int>(held_until - now) > 0 ? held : 0;
}

DWORD WINAPI GetState(DWORD index, XINPUT_STATE *state)
{
    if (index >= SLOTS || !state)
        return ERROR_BAD_ARGUMENTS;
    EnterCriticalSection(&lock);
    Update();
    SDL_Gamepad *pad = slots[index];
    if (!pad || !SDL_GamepadConnected(pad)) {
        LeaveCriticalSection(&lock);
        if (index == 0 && config::Get().fake_pad) {   // no pad plugged in, just the fake presses
            XINPUT_GAMEPAD fake = {};
            fake.wButtons = FakeButtons();
            if (!display::BackgroundInput() && !display::GameHasFocus())
                fake = XINPUT_GAMEPAD();
            if (memcmp(&fake, &state->Gamepad, sizeof(fake)) != 0)
                ++packet[0];
            state->dwPacketNumber = packet[0];
            state->Gamepad = fake;
            return ERROR_SUCCESS;
        }
        return ERROR_DEVICE_NOT_CONNECTED;
    }

    XINPUT_GAMEPAD g = {};
    struct Map {
        SDL_GamepadButton button;
        WORD bit;
    };
    static const Map buttons[] = {
        {SDL_GAMEPAD_BUTTON_SOUTH, XINPUT_GAMEPAD_A},
        {SDL_GAMEPAD_BUTTON_EAST, XINPUT_GAMEPAD_B},
        {SDL_GAMEPAD_BUTTON_WEST, XINPUT_GAMEPAD_X},
        {SDL_GAMEPAD_BUTTON_NORTH, XINPUT_GAMEPAD_Y},
        {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, XINPUT_GAMEPAD_LEFT_SHOULDER},
        {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER},
        {SDL_GAMEPAD_BUTTON_BACK, XINPUT_GAMEPAD_BACK},
        {SDL_GAMEPAD_BUTTON_START, XINPUT_GAMEPAD_START},
        {SDL_GAMEPAD_BUTTON_LEFT_STICK, XINPUT_GAMEPAD_LEFT_THUMB},
        {SDL_GAMEPAD_BUTTON_RIGHT_STICK, XINPUT_GAMEPAD_RIGHT_THUMB},
        {SDL_GAMEPAD_BUTTON_DPAD_UP, XINPUT_GAMEPAD_DPAD_UP},
        {SDL_GAMEPAD_BUTTON_DPAD_DOWN, XINPUT_GAMEPAD_DPAD_DOWN},
        {SDL_GAMEPAD_BUTTON_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_LEFT},
        {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, XINPUT_GAMEPAD_DPAD_RIGHT},
    };
    for (const Map &m : buttons)
        if (SDL_GetGamepadButton(pad, m.button))
            g.wButtons |= m.bit;
    g.bLeftTrigger = Trigger(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER));
    g.bRightTrigger = Trigger(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER));
    g.sThumbLX = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX);
    g.sThumbLY = StickY(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY));
    g.sThumbRX = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTX);
    g.sThumbRY = StickY(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTY));

    if (index == 0)
        g.wButtons |= FakeButtons();
    if (!display::BackgroundInput() && !display::GameHasFocus())
        g = XINPUT_GAMEPAD();   // background input off, nobody's touching it
    if (memcmp(&g, &state->Gamepad, sizeof(g)) != 0)
        ++packet[index];
    state->dwPacketNumber = packet[index];
    state->Gamepad = g;
    LeaveCriticalSection(&lock);
    return ERROR_SUCCESS;
}

DWORD WINAPI SetState(DWORD index, XINPUT_VIBRATION *vibration)
{
    if (index >= SLOTS || !vibration)
        return ERROR_BAD_ARGUMENTS;
    EnterCriticalSection(&lock);
    SDL_Gamepad *pad = sdl_ready ? slots[index] : nullptr;
    if (pad && config::Get().rumble)
        SDL_RumbleGamepad(pad, vibration->wLeftMotorSpeed, vibration->wRightMotorSpeed, 1000);
    LeaveCriticalSection(&lock);
    return pad ? ERROR_SUCCESS : ERROR_DEVICE_NOT_CONNECTED;
}

// Hiding the DirectInput controllers.
// IDirectInput8::EnumDevices is vtable entry 4. Its callback gets a
// DIDEVICEINSTANCE (A or W, the device type is at the same offset in both).
const int DINPUT_ENUM_DEVICES = 4;
const uint32_t DEVICE_TYPE_OFFSET = 4 + 16 + 16;   // dwSize, guidInstance, guidProduct
const BYTE DI8DEVTYPE_KEYBOARD_ = 0x13;
const BYTE DI8DEVTYPE_MOUSE_ = 0x12;

typedef BOOL(CALLBACK *EnumCallback)(const void *instance, void *context);
typedef HRESULT(STDMETHODCALLTYPE *EnumDevicesFn)(void *, DWORD, EnumCallback, void *, DWORD);
typedef HRESULT(WINAPI *DirectInput8CreateFn)(HINSTANCE, DWORD, REFIID, void **, void *);
EnumDevicesFn real_enum_devices;
DirectInput8CreateFn real_directinput8_create;

struct EnumContext {
    EnumCallback callback;
    void *context;
};

BOOL CALLBACK OnlyKeyboardAndMouse(const void *instance, void *context)
{
    EnumContext *c = static_cast<EnumContext *>(context);
    BYTE type = static_cast<BYTE>(*reinterpret_cast<const DWORD *>(static_cast<const BYTE *>(instance) +
                                                                   DEVICE_TYPE_OFFSET));
    if (type != DI8DEVTYPE_KEYBOARD_ && type != DI8DEVTYPE_MOUSE_)
        return TRUE;   // DIENUM_CONTINUE, skip it
    return c->callback(instance, c->context);
}

HRESULT STDMETHODCALLTYPE EnumDevices(void *self, DWORD type, EnumCallback callback, void *context, DWORD flags)
{
    EnumContext wrapped = {callback, context};
    return real_enum_devices(self, type, OnlyKeyboardAndMouse, &wrapped, flags);
}

HRESULT WINAPI DirectInput8Create(HINSTANCE instance, DWORD version, REFIID iid, void **out, void *outer)
{
    HRESULT result = real_directinput8_create(instance, version, iid, out, outer);
    if (SUCCEEDED(result) && out && *out) {
        void *original = patch::ReplaceVtableEntry(*out, DINPUT_ENUM_DEVICES, reinterpret_cast<void *>(EnumDevices));
        if (original)
            real_enum_devices = reinterpret_cast<EnumDevicesFn>(original);
    }
    return result;
}

}  // namespace

bool Install()
{
    const config::Settings &settings = config::Get();
    InitializeCriticalSectionAndSpinCount(&lock, 4000);
    bool ok = true;
    if (settings.sdl_controllers) {
        ok &= patch::ReplacePointer(IMPORT_XINPUT_GET_STATE, reinterpret_cast<void *>(GetState)) != nullptr;
        ok &= patch::ReplacePointer(IMPORT_XINPUT_SET_STATE, reinterpret_cast<void *>(SetState)) != nullptr;
    }
    if (settings.hide_directinput_pads) {
        real_directinput8_create = reinterpret_cast<DirectInput8CreateFn>(
            patch::ReplacePointer(IMPORT_DIRECTINPUT8_CREATE, reinterpret_cast<void *>(DirectInput8Create)));
        ok &= real_directinput8_create != nullptr;
    }
    return ok;
}

}  // namespace gamepads
