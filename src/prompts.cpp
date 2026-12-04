#include "prompts.h"
#include "config.h"
#include "log.h"
#include "patch.h"

#include <d3d9.h>
#include <stdio.h>
#include <string.h>
#include <vector>

namespace prompts {

namespace {

const int DEVICE_PRESENT = 17;
const int DEVICE_CREATE_TEXTURE = 23;
const int DEVICE_EX_PRESENT_EX = 121;
const int UNKNOWN_RELEASE = 2;
const int TEXTURE_GET_LEVEL_DESC = 17;
const int TEXTURE_LOCK_RECT = 19;
const int TEXTURE_UNLOCK_RECT = 20;

struct Pair {
    UINT width, height;
    D3DFORMAT format;
    std::vector<BYTE> xbox, playstation;
};
std::vector<Pair> pairs;

// a texture on the card that's one of the pairs
struct Known {
    IDirect3DTexture9 *texture;
    size_t pair;
};
std::vector<Known> known;

// a level 0 lock in progress, so UnlockRect can look at the pixels
struct Lock {
    IDirect3DTexture9 *texture;
    BYTE *bits;
    INT pitch;
};
std::vector<Lock> locks;

CRITICAL_SECTION lock;
volatile LONG want_playstation;    // what the screen should show
LONG showing_playstation;          // what the known textures hold
bool swapping;                     // our own Lock/Unlock, don't look at it

typedef HRESULT(STDMETHODCALLTYPE *PresentFn)(IDirect3DDevice9 *, const RECT *, const RECT *, HWND, const RGNDATA *);
typedef HRESULT(STDMETHODCALLTYPE *PresentExFn)(IDirect3DDevice9Ex *, const RECT *, const RECT *, HWND,
                                                const RGNDATA *, DWORD);
typedef HRESULT(STDMETHODCALLTYPE *CreateTextureFn)(IDirect3DDevice9 *, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL,
                                                    IDirect3DTexture9 **, HANDLE *);
typedef ULONG(STDMETHODCALLTYPE *ReleaseFn)(IDirect3DTexture9 *);
typedef HRESULT(STDMETHODCALLTYPE *LockRectFn)(IDirect3DTexture9 *, UINT, D3DLOCKED_RECT *, const RECT *, DWORD);
typedef HRESULT(STDMETHODCALLTYPE *UnlockRectFn)(IDirect3DTexture9 *, UINT);
typedef HRESULT(STDMETHODCALLTYPE *GetLevelDescFn)(IDirect3DTexture9 *, UINT, D3DSURFACE_DESC *);

PresentFn real_present;
PresentExFn real_present_ex;
CreateTextureFn real_create_texture;
ReleaseFn real_release;
LockRectFn real_lock_rect;
UnlockRectFn real_unlock_rect;

// DXT5, rows of 4x4 blocks, 16 bytes a block
UINT RowBytes(const Pair &p) { return p.width / 4 * 16; }
UINT Rows(const Pair &p) { return p.height / 4; }

bool Matches(const BYTE *bits, INT pitch, const Pair &p, const std::vector<BYTE> &image)
{
    UINT row = RowBytes(p);
    for (UINT y = 0; y < Rows(p); ++y)
        if (memcmp(bits + y * pitch, image.data() + y * row, row) != 0)
            return false;
    return true;
}

void Write(BYTE *bits, INT pitch, const Pair &p, const std::vector<BYTE> &image)
{
    UINT row = RowBytes(p);
    for (UINT y = 0; y < Rows(p); ++y)
        memcpy(bits + y * pitch, image.data() + y * row, row);
}

// Rewrites every texture we know with the set we want now. Render thread only.
void ApplyWanted()
{
    LONG want = want_playstation;
    if (want == showing_playstation)
        return;
    EnterCriticalSection(&lock);
    swapping = true;
    for (const Known &k : known) {
        const Pair &p = pairs[k.pair];
        D3DLOCKED_RECT locked;
        if (FAILED(real_lock_rect(k.texture, 0, &locked, nullptr, 0)))
            continue;
        Write(static_cast<BYTE *>(locked.pBits), locked.Pitch, p, want ? p.playstation : p.xbox);
        real_unlock_rect(k.texture, 0);
    }
    swapping = false;
    showing_playstation = want;
    Log("switched %u icon textures to %s", static_cast<unsigned>(known.size()), want ? "PlayStation" : "Xbox");
    LeaveCriticalSection(&lock);
}

HRESULT STDMETHODCALLTYPE LockRect(IDirect3DTexture9 *texture, UINT level, D3DLOCKED_RECT *locked, const RECT *rect,
                                   DWORD flags)
{
    HRESULT result = real_lock_rect(texture, level, locked, rect, flags);
    if (SUCCEEDED(result) && level == 0 && !rect && !swapping && !(flags & D3DLOCK_READONLY)) {
        EnterCriticalSection(&lock);
        locks.push_back({texture, static_cast<BYTE *>(locked->pBits), locked->Pitch});
        LeaveCriticalSection(&lock);
    }
    return result;
}

HRESULT STDMETHODCALLTYPE UnlockRect(IDirect3DTexture9 *texture, UINT level)
{
    if (level == 0 && !swapping) {
        EnterCriticalSection(&lock);
        for (size_t i = 0; i < locks.size(); ++i) {
            if (locks[i].texture != texture)
                continue;
            Lock l = locks[i];
            locks.erase(locks.begin() + i);
            D3DSURFACE_DESC desc;
            typedef HRESULT(STDMETHODCALLTYPE * Fn)(IDirect3DTexture9 *, UINT, D3DSURFACE_DESC *);
            Fn get_desc = reinterpret_cast<Fn>((*reinterpret_cast<void ***>(texture))[TEXTURE_GET_LEVEL_DESC]);
            if (SUCCEEDED(get_desc(texture, 0, &desc))) {
                for (size_t p = 0; p < pairs.size(); ++p) {
                    const Pair &pair = pairs[p];
                    if (desc.Width != pair.width || desc.Height != pair.height || desc.Format != pair.format)
                        continue;
                    if (Matches(l.bits, l.pitch, pair, pair.xbox) || Matches(l.bits, l.pitch, pair, pair.playstation)) {
                        bool already = false;
                        for (const Known &k : known)
                            already |= k.texture == texture;
                        if (!already) {
                            known.push_back({texture, p});
                            Log("found icon texture %u (%ux%u)", static_cast<unsigned>(p), pair.width, pair.height);
                        }
                        // just uploaded, make it the set that's on screen
                        Write(l.bits, l.pitch, pair, showing_playstation ? pair.playstation : pair.xbox);
                        break;
                    }
                }
            }
            break;
        }
        LeaveCriticalSection(&lock);
    }
    return real_unlock_rect(texture, level);
}

ULONG STDMETHODCALLTYPE Release(IDirect3DTexture9 *texture)
{
    // forget the texture when it's going away
    texture->AddRef();
    ULONG left = real_release(texture) - 1;
    if (left == 0) {
        EnterCriticalSection(&lock);
        for (size_t i = 0; i < known.size(); ++i)
            if (known[i].texture == texture) {
                known.erase(known.begin() + i);
                break;
            }
        LeaveCriticalSection(&lock);
    }
    return real_release(texture);
}

HRESULT STDMETHODCALLTYPE CreateTexture(IDirect3DDevice9 *device, UINT width, UINT height, UINT levels, DWORD usage,
                                        D3DFORMAT format, D3DPOOL pool, IDirect3DTexture9 **texture, HANDLE *shared)
{
    HRESULT result = real_create_texture(device, width, height, levels, usage, format, pool, texture, shared);
    if (SUCCEEDED(result) && texture && *texture && !real_lock_rect) {
        // all textures share one vtable, hook it on the first one
        real_lock_rect = reinterpret_cast<LockRectFn>(
            patch::ReplaceVtableEntry(*texture, TEXTURE_LOCK_RECT, reinterpret_cast<void *>(LockRect)));
        real_unlock_rect = reinterpret_cast<UnlockRectFn>(
            patch::ReplaceVtableEntry(*texture, TEXTURE_UNLOCK_RECT, reinterpret_cast<void *>(UnlockRect)));
        real_release = reinterpret_cast<ReleaseFn>(
            patch::ReplaceVtableEntry(*texture, UNKNOWN_RELEASE, reinterpret_cast<void *>(Release)));
    }
    return result;
}

HRESULT STDMETHODCALLTYPE Present(IDirect3DDevice9 *device, const RECT *a, const RECT *b, HWND w, const RGNDATA *r)
{
    ApplyWanted();
    return real_present(device, a, b, w, r);
}

HRESULT STDMETHODCALLTYPE PresentEx(IDirect3DDevice9Ex *device, const RECT *a, const RECT *b, HWND w,
                                    const RGNDATA *r, DWORD flags)
{
    ApplyWanted();
    return real_present_ex(device, a, b, w, r, flags);
}

bool LoadPairs()
{
    char path[MAX_PATH];
    GetModuleFileNameA(nullptr, path, MAX_PATH);
    char *slash = strrchr(path, '\\');
    if (!slash)
        return false;
    strcpy_s(slash + 1, path + MAX_PATH - (slash + 1), "mk9_qol_prompts.bin");
    FILE *file = nullptr;
    if (fopen_s(&file, path, "rb") || !file)
        return false;
    char magic[4];
    UINT version = 0, count = 0;
    bool ok = fread(magic, 4, 1, file) == 1 && memcmp(magic, "MKPR", 4) == 0 && fread(&version, 4, 1, file) == 1 &&
              version == 1 && fread(&count, 4, 1, file) == 1 && count < 256;
    for (UINT i = 0; ok && i < count; ++i) {
        UINT header[4];
        ok = fread(header, sizeof(header), 1, file) == 1 && header[3] < (16u << 20);
        if (!ok)
            break;
        Pair p;
        p.width = header[0];
        p.height = header[1];
        p.format = static_cast<D3DFORMAT>(header[2]);
        p.xbox.resize(header[3]);
        p.playstation.resize(header[3]);
        ok = fread(p.xbox.data(), header[3], 1, file) == 1 && fread(p.playstation.data(), header[3], 1, file) == 1 &&
             header[3] == RowBytes(p) * Rows(p);
        if (ok)
            pairs.push_back(std::move(p));
    }
    fclose(file);
    return ok && !pairs.empty();
}

}  // namespace

bool Install()
{
    InitializeCriticalSectionAndSpinCount(&lock, 4000);
    if (config::Get().prompts == config::PROMPTS_PLAYSTATION)
        want_playstation = 1;
    return LoadPairs();
}

void HookDevice(IDirect3DDevice9 *device, bool is_ex)
{
    if (pairs.empty() || config::Get().prompts == config::PROMPTS_XBOX)
        return;
    void *original = patch::ReplaceVtableEntry(device, DEVICE_CREATE_TEXTURE, reinterpret_cast<void *>(CreateTexture));
    if (original)
        real_create_texture = reinterpret_cast<CreateTextureFn>(original);
    original = patch::ReplaceVtableEntry(device, DEVICE_PRESENT, reinterpret_cast<void *>(Present));
    if (original)
        real_present = reinterpret_cast<PresentFn>(original);
    if (is_ex) {
        original = patch::ReplaceVtableEntry(device, DEVICE_EX_PRESENT_EX, reinterpret_cast<void *>(PresentEx));
        if (original)
            real_present_ex = reinterpret_cast<PresentExFn>(original);
    }
}

void ControllerChanged(bool playstation)
{
    config::Prompts setting = config::Get().prompts;
    bool use = setting == config::PROMPTS_PLAYSTATION || (setting == config::PROMPTS_AUTO && playstation);
    InterlockedExchange(&want_playstation, use ? 1 : 0);
}

}  // namespace prompts
