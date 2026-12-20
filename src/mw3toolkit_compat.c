/* Small C shims so the C++ ImGui objects (compiled with MinGW g++) can call
 * ucrtbase through the Winelib C runtime instead of libmingwex. */
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <corecrt_stdio_config.h>

int __cdecl __mingw_vsnprintf(char *str, size_t len, const char *fmt, va_list ap)
{
    return vsnprintf(str, len, fmt, ap);
}

int __cdecl __mingw_vsscanf(const char *str, const char *fmt, va_list ap)
{
    return __stdio_common_vsscanf(_CRT_INTERNAL_LOCAL_SCANF_OPTIONS, str, (size_t)-1, fmt, NULL, ap);
}

int __cdecl __mingw_vfprintf(FILE *file, const char *fmt, va_list ap)
{
    return vfprintf(file, fmt, ap);
}

/* Single-threaded (D3D9 render thread) C++ static guard support for
 * imgui_impl_win32.cpp's local HMODULE caches. */
int __cdecl __cxa_guard_acquire(long long *guard)
{
    return *(volatile char *)guard == 0;
}

void __cdecl __cxa_guard_release(long long *guard)
{
    *(volatile char *)guard = 1;
}
