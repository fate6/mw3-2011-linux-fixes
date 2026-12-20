/*
 * Windows proxy build of the MW3 2011 fix helper.
 *
 * This DLL is named winhttp.dll so the game loads it from its own folder,
 * but all WinHttp* calls are forwarded to the real Microsoft winhttp.dll
 * from %SystemRoot%\System32.  That keeps normal Windows networking intact
 * (no Wine winhttp implementation and no Wine online-fix patch).
 *
 * The embedded helper is the same code used by the Proton build:
 * FPS/FOV/weapon-FOV/sensitivity/ultrawide fixes + ImGui overlay (Insert).
 */

#include <windows.h>
#include <winhttp.h>
#include <string.h>

void mw3toolkit_init(HINSTANCE hinst);

static HMODULE g_sys_winhttp;
static INIT_ONCE g_load_once = INIT_ONCE_STATIC_INIT;

typedef HINTERNET (WINAPI *fn_WinHttpOpen)(LPCWSTR, DWORD, LPCWSTR, LPCWSTR, DWORD);
typedef HINTERNET (WINAPI *fn_WinHttpConnect)(HINTERNET, LPCWSTR, INTERNET_PORT, DWORD);
typedef HINTERNET (WINAPI *fn_WinHttpOpenRequest)(HINTERNET, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR *, DWORD);
typedef BOOL (WINAPI *fn_WinHttpSendRequest)(HINTERNET, LPCWSTR, DWORD, LPVOID, DWORD, DWORD, DWORD_PTR);
typedef BOOL (WINAPI *fn_WinHttpReceiveResponse)(HINTERNET, LPVOID);
typedef BOOL (WINAPI *fn_WinHttpWriteData)(HINTERNET, LPCVOID, DWORD, LPDWORD);
typedef BOOL (WINAPI *fn_WinHttpReadData)(HINTERNET, LPVOID, DWORD, LPDWORD);
typedef BOOL (WINAPI *fn_WinHttpQueryHeaders)(HINTERNET, DWORD, LPCWSTR, LPVOID, LPDWORD, LPDWORD);
typedef BOOL (WINAPI *fn_WinHttpQueryDataAvailable)(HINTERNET, LPDWORD);
typedef BOOL (WINAPI *fn_WinHttpSetOption)(HINTERNET, DWORD, LPVOID, DWORD);
typedef BOOL (WINAPI *fn_WinHttpSetTimeouts)(HINTERNET, int, int, int, int);
typedef WINHTTP_STATUS_CALLBACK (WINAPI *fn_WinHttpSetStatusCallback)(HINTERNET, WINHTTP_STATUS_CALLBACK, DWORD, DWORD_PTR);
typedef BOOL (WINAPI *fn_WinHttpAddRequestHeaders)(HINTERNET, LPCWSTR, DWORD, DWORD);
typedef BOOL (WINAPI *fn_WinHttpCloseHandle)(HINTERNET);
typedef BOOL (WINAPI *fn_WinHttpCrackUrl)(LPCWSTR, DWORD, DWORD, LPURL_COMPONENTS);

static fn_WinHttpOpen p_WinHttpOpen;
static fn_WinHttpConnect p_WinHttpConnect;
static fn_WinHttpOpenRequest p_WinHttpOpenRequest;
static fn_WinHttpSendRequest p_WinHttpSendRequest;
static fn_WinHttpReceiveResponse p_WinHttpReceiveResponse;
static fn_WinHttpWriteData p_WinHttpWriteData;
static fn_WinHttpReadData p_WinHttpReadData;
static fn_WinHttpQueryHeaders p_WinHttpQueryHeaders;
static fn_WinHttpQueryDataAvailable p_WinHttpQueryDataAvailable;
static fn_WinHttpSetOption p_WinHttpSetOption;
static fn_WinHttpSetTimeouts p_WinHttpSetTimeouts;
static fn_WinHttpSetStatusCallback p_WinHttpSetStatusCallback;
static fn_WinHttpAddRequestHeaders p_WinHttpAddRequestHeaders;
static fn_WinHttpCloseHandle p_WinHttpCloseHandle;
static fn_WinHttpCrackUrl p_WinHttpCrackUrl;

static BOOL CALLBACK load_system_winhttp(PINIT_ONCE once, PVOID param, PVOID *context)
{
    WCHAR dir[MAX_PATH];
    WCHAR path[MAX_PATH + 32];
    UINT n;

    (void)once; (void)param; (void)context;
    n = GetSystemDirectoryW(dir, MAX_PATH);
    if (!n || n >= MAX_PATH) return TRUE;
    wcscpy(path, dir);
    wcscat(path, L"\\winhttp.dll");
    g_sys_winhttp = LoadLibraryW(path);
    if (!g_sys_winhttp) return TRUE;

#define RESOLVE(name) p_##name = (fn_##name)(void *)GetProcAddress(g_sys_winhttp, #name)
    RESOLVE(WinHttpOpen);
    RESOLVE(WinHttpConnect);
    RESOLVE(WinHttpOpenRequest);
    RESOLVE(WinHttpSendRequest);
    RESOLVE(WinHttpReceiveResponse);
    RESOLVE(WinHttpWriteData);
    RESOLVE(WinHttpReadData);
    RESOLVE(WinHttpQueryHeaders);
    RESOLVE(WinHttpQueryDataAvailable);
    RESOLVE(WinHttpSetOption);
    RESOLVE(WinHttpSetTimeouts);
    RESOLVE(WinHttpSetStatusCallback);
    RESOLVE(WinHttpAddRequestHeaders);
    RESOLVE(WinHttpCloseHandle);
    RESOLVE(WinHttpCrackUrl);
#undef RESOLVE
    return TRUE;
}

static BOOL ensure_system_winhttp(void)
{
    if (!g_sys_winhttp)
        InitOnceExecuteOnce(&g_load_once, load_system_winhttp, NULL, NULL);
    if (!g_sys_winhttp)
        SetLastError(ERROR_MOD_NOT_FOUND);
    return g_sys_winhttp != NULL;
}

HINTERNET WINAPI WinHttpOpen(LPCWSTR agent, DWORD access, LPCWSTR proxy, LPCWSTR bypass, DWORD flags)
{
    if (!ensure_system_winhttp() || !p_WinHttpOpen) return NULL;
    return p_WinHttpOpen(agent, access, proxy, bypass, flags);
}

HINTERNET WINAPI WinHttpConnect(HINTERNET session, LPCWSTR server, INTERNET_PORT port, DWORD reserved)
{
    if (!ensure_system_winhttp() || !p_WinHttpConnect) return NULL;
    return p_WinHttpConnect(session, server, port, reserved);
}

HINTERNET WINAPI WinHttpOpenRequest(HINTERNET connect, LPCWSTR verb, LPCWSTR object, LPCWSTR version,
                                    LPCWSTR referrer, LPCWSTR *accept_types, DWORD flags)
{
    if (!ensure_system_winhttp() || !p_WinHttpOpenRequest) return NULL;
    return p_WinHttpOpenRequest(connect, verb, object, version, referrer, accept_types, flags);
}

BOOL WINAPI WinHttpSendRequest(HINTERNET request, LPCWSTR headers, DWORD headers_len,
                               LPVOID optional, DWORD optional_len, DWORD total_len, DWORD_PTR context)
{
    if (!ensure_system_winhttp() || !p_WinHttpSendRequest) return FALSE;
    return p_WinHttpSendRequest(request, headers, headers_len, optional, optional_len, total_len, context);
}

BOOL WINAPI WinHttpReceiveResponse(HINTERNET request, LPVOID reserved)
{
    if (!ensure_system_winhttp() || !p_WinHttpReceiveResponse) return FALSE;
    return p_WinHttpReceiveResponse(request, reserved);
}

BOOL WINAPI WinHttpWriteData(HINTERNET request, LPCVOID buffer, DWORD to_write, LPDWORD written)
{
    if (!ensure_system_winhttp() || !p_WinHttpWriteData) return FALSE;
    return p_WinHttpWriteData(request, buffer, to_write, written);
}

BOOL WINAPI WinHttpReadData(HINTERNET request, LPVOID buffer, DWORD to_read, LPDWORD read)
{
    if (!ensure_system_winhttp() || !p_WinHttpReadData) return FALSE;
    return p_WinHttpReadData(request, buffer, to_read, read);
}

BOOL WINAPI WinHttpQueryHeaders(HINTERNET request, DWORD level, LPCWSTR name,
                                LPVOID buffer, LPDWORD buffer_len, LPDWORD index)
{
    if (!ensure_system_winhttp() || !p_WinHttpQueryHeaders) return FALSE;
    return p_WinHttpQueryHeaders(request, level, name, buffer, buffer_len, index);
}

BOOL WINAPI WinHttpQueryDataAvailable(HINTERNET request, LPDWORD available)
{
    if (!ensure_system_winhttp() || !p_WinHttpQueryDataAvailable) return FALSE;
    return p_WinHttpQueryDataAvailable(request, available);
}

BOOL WINAPI WinHttpSetOption(HINTERNET internet, DWORD option, LPVOID buffer, DWORD buffer_len)
{
    if (!ensure_system_winhttp() || !p_WinHttpSetOption) return FALSE;
    return p_WinHttpSetOption(internet, option, buffer, buffer_len);
}

BOOL WINAPI WinHttpSetTimeouts(HINTERNET internet, int resolve_timeout, int connect_timeout,
                               int send_timeout, int receive_timeout)
{
    if (!ensure_system_winhttp() || !p_WinHttpSetTimeouts) return FALSE;
    return p_WinHttpSetTimeouts(internet, resolve_timeout, connect_timeout, send_timeout, receive_timeout);
}

WINHTTP_STATUS_CALLBACK WINAPI WinHttpSetStatusCallback(HINTERNET internet, WINHTTP_STATUS_CALLBACK callback,
                                                        DWORD flags, DWORD_PTR reserved)
{
    if (!ensure_system_winhttp() || !p_WinHttpSetStatusCallback)
        return WINHTTP_INVALID_STATUS_CALLBACK;
    return p_WinHttpSetStatusCallback(internet, callback, flags, reserved);
}

BOOL WINAPI WinHttpAddRequestHeaders(HINTERNET request, LPCWSTR headers, DWORD headers_len, DWORD modifiers)
{
    if (!ensure_system_winhttp() || !p_WinHttpAddRequestHeaders) return FALSE;
    return p_WinHttpAddRequestHeaders(request, headers, headers_len, modifiers);
}

BOOL WINAPI WinHttpCloseHandle(HINTERNET internet)
{
    if (!ensure_system_winhttp() || !p_WinHttpCloseHandle) return FALSE;
    return p_WinHttpCloseHandle(internet);
}

BOOL WINAPI WinHttpCrackUrl(LPCWSTR url, DWORD url_len, DWORD flags, LPURL_COMPONENTS components)
{
    if (!ensure_system_winhttp() || !p_WinHttpCrackUrl) return FALSE;
    return p_WinHttpCrackUrl(url, url_len, flags, components);
}

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(hinst);
        mw3toolkit_init(hinst);
    }
    return TRUE;
}
