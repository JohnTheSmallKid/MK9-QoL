#include "log.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <share.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static FILE *log_file;
static CRITICAL_SECTION log_lock;
static bool log_opened;

void Log(const char *format, ...)
{
    if (!log_opened) {
        log_opened = true;
        InitializeCriticalSection(&log_lock);
        char path[MAX_PATH];
        GetModuleFileNameA(nullptr, path, MAX_PATH);
        char *slash = strrchr(path, '\\');
        if (slash)
            strcpy_s(slash + 1, path + MAX_PATH - (slash + 1), "mk9_qol.log");
        // shared for reading so you can open it while the game runs
        log_file = _fsopen(path, "w", _SH_DENYWR);
    }
    if (!log_file)
        return;
    EnterCriticalSection(&log_lock);
    va_list args;
    va_start(args, format);
    vfprintf(log_file, format, args);
    va_end(args);
    fputc('\n', log_file);
    fflush(log_file);
    LeaveCriticalSection(&log_lock);
}
