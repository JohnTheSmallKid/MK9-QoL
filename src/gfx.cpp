#include "gfx.h"
#include "log.h"
#include "patch.h"
#include "swf_patch.h"

#include <string.h>
#include <vector>

namespace gfx {

namespace {

// GFxMovieRoot's vtable, from SetVariable (0x00AC7810) on. GetVariable and
// the printf style Invoke come right after it.
const uint32_t MOVIE_VTABLE_SET_VARIABLE = 0x00D92BE8;
const int MOVIE_INVOKE = 6;

// GFxValue: object interface, type, value.
struct Value {
    void *object_interface;
    int type;
    union {
        bool boolean;
        const wchar_t *wide;
        double number;
    };
};
const int VALUE_BOOL = 2;
const int VALUE_STRING_W = 5;
const int SET_NORMAL = 0;
const int SET_PERMANENT = 2;

typedef bool(__fastcall *SetVariableFn)(void *movie, void *, const char *path, const Value *value, int how);
typedef bool(__cdecl *InvokeFn)(void *movie, const char *function, Value *result, const char *format, ...);

SetVariableFn real_set_variable;
void *options_movie, *pause_movie;

bool __fastcall SetVariable(void *movie, void *, const char *path, const Value *value, int how)
{
    if (path) {
        if (strncmp(path, "video.", 6) == 0 || strncmp(path, "gameplay.", 9) == 0)
            options_movie = movie;
        else if (strncmp(path, "mc_selections.", 14) == 0)
            pause_movie = movie;
    }
    return real_set_variable(movie, nullptr, path, value, how);
}

// MK9's GFxFileOpener (0x004DB900) finds the movie's package object and hands
// its bytes to a memory file here: 0x004FE740(file, url, data, size), thiscall.
const uint32_t MEMORY_FILE_CALL = 0x004DBA58;
const uint32_t MEMORY_FILE_INIT = 0x004FE740;
typedef void *(__fastcall *MemoryFileInitFn)(void *file, void *, const char *url, const uint8_t *data, int size);

struct PatchedMovie {
    const uint8_t *original;
    int size;
    std::vector<uint8_t> bytes;
};
PatchedMovie patched[4];
int patched_count;

void *__fastcall MemoryFileInit(void *file, void *, const char *url, const uint8_t *data, int size)
{
    MemoryFileInitFn real = reinterpret_cast<MemoryFileInitFn>(MEMORY_FILE_INIT);
    if (!data || size < 32 || memcmp(data, "GFX", 3) != 0)
        return real(file, nullptr, url, data, size);

    // patched before (the game opens the same movie again later)
    for (int i = 0; i < patched_count; ++i)
        if (patched[i].original == data && patched[i].size == size)
            return real(file, nullptr, url, patched[i].bytes.data(), static_cast<int>(patched[i].bytes.size()));

    std::vector<uint8_t> bytes;
    if (patched_count == 4 || !(swf_patch::PatchOptionsMovie(data, size, bytes) || swf_patch::PatchPauseMovie(data, size, bytes)))
        return real(file, nullptr, url, data, size);

    // the package has a few bytes after the movie, keep them
    uint32_t declared = *reinterpret_cast<const uint32_t *>(data + 4);
    if (declared < static_cast<uint32_t>(size))
        bytes.insert(bytes.end(), data + declared, data + size);
    PatchedMovie &movie = patched[patched_count++];
    movie.original = data;
    movie.size = size;
    movie.bytes.swap(bytes);
    Log("patched movie %s (%d -> %u bytes)", url ? url : "?", size, static_cast<unsigned>(movie.bytes.size()));
    return real(file, nullptr, url, movie.bytes.data(), static_cast<int>(movie.bytes.size()));
}

}  // namespace

void Install()
{
    real_set_variable = reinterpret_cast<SetVariableFn>(
        patch::ReplacePointer(MOVIE_VTABLE_SET_VARIABLE, reinterpret_cast<void *>(SetVariable)));
    if (!patch::RedirectCall(MEMORY_FILE_CALL, MEMORY_FILE_INIT, reinterpret_cast<void *>(MemoryFileInit)))
        Log("movie loader isn't what I expected, menus stay as they are");
}

void *OptionsMovie() { return options_movie; }
void *PauseMovie() { return pause_movie; }

void SetText(void *movie, const char *path, const wchar_t *text, bool keep)
{
    if (!movie)
        return;
    Value value = {};
    value.type = VALUE_STRING_W;
    value.wide = text;
    real_set_variable(movie, nullptr, path, &value, keep ? SET_PERMANENT : SET_NORMAL);
}

void SetVisible(void *movie, const char *path, bool visible)
{
    if (!movie)
        return;
    Value value = {};
    value.type = VALUE_BOOL;
    value.boolean = visible;
    real_set_variable(movie, nullptr, path, &value, SET_NORMAL);
}

void Call(void *movie, const char *function, const char *argument)
{
    if (!movie)
        return;
    InvokeFn invoke = reinterpret_cast<InvokeFn>(reinterpret_cast<void **>(MOVIE_VTABLE_SET_VARIABLE)[MOVIE_INVOKE]);
    invoke(movie, function, nullptr, "%s", argument);
}

}  // namespace gfx
