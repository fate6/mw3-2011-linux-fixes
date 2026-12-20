/*
 * mw3toolkit_overlay.cpp - in-game ImGui menu for MW3 (2011) on Proton/Wine.
 *
 * The game imports Direct3DCreate9 from d3d9.dll.  We patch that IAT entry
 * from DllMain so we can wrap IDirect3D9::CreateDevice, hook the device's
 * EndScene/Reset methods, and draw an ImGui window through the game's own
 * D3D9 device (DXVK d3d9 under Proton).  The menu edits the same live config
 * used by the patcher thread; changes apply immediately and "Save" writes
 * mw3toolkit.ini next to winhttp.dll.
 *
 * Menu key: Insert (toggles the overlay).  While open the menu captures
 * keyboard/mouse messages and releases the game's cursor clip.
 */

#include <windows.h>
#include <stdarg.h>
#include <d3d9.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx9.h"
#include "mw3toolkit_api.h"
#include "mw3toolkit_gfx.h"
#include "mw3toolkit_mods.h"
#include "mw3toolkit_ui.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

#define D3D9_VTBL_COUNT 17       /* IDirect3D9 has methods 0..16 */
#define D3D9_IDX_CREATEDEVICE 16
#define DEV9_VTBL_COUNT 119      /* IDirect3DDevice9 has methods 0..118 */
#define DEV9_IDX_RESET 16
#define DEV9_IDX_ENDSCENE 42

typedef IDirect3D9 * (WINAPI *Direct3DCreate9Fn)(UINT);
typedef HRESULT (STDMETHODCALLTYPE *CreateDeviceFn)(IDirect3D9 *, UINT, D3DDEVTYPE,
                                                    HWND, DWORD,
                                                    D3DPRESENT_PARAMETERS *,
                                                    IDirect3DDevice9 **);
typedef HRESULT (STDMETHODCALLTYPE *EndSceneFn)(IDirect3DDevice9 *);
typedef HRESULT (STDMETHODCALLTYPE *ResetFn)(IDirect3DDevice9 *, D3DPRESENT_PARAMETERS *);

static Direct3DCreate9Fn g_real_Create9;
static CreateDeviceFn g_real_CreateDevice;
static EndSceneFn g_real_EndScene;
static ResetFn g_real_Reset;

static void *g_d3d9_orig_vtable[D3D9_VTBL_COUNT];
static void *g_device_vtable[DEV9_VTBL_COUNT];
static void *g_patched_d3d9_vtable;
static void *g_patched_device_vtable;
static void overlay_logf(const char *fmt, ...);

static IDirect3DDevice9 *g_overlay_device;
static HWND g_game_hwnd;
static HWND g_overlay_hwnd;
static WNDPROC g_orig_wndproc;
static bool g_subclassed;
static int g_insert_down;
static bool g_imgui_ready;
static bool g_menu_open;
static bool g_overlay_logged;
static double g_save_notice_until;
static int g_save_notice_ok;
static double g_reload_notice_until;
static int g_reload_notice_ok;
static volatile LONG g_device_created;
static volatile LONG g_frame_rendered;
static bool g_device_hooked;

struct gfx_tex_request
{
    const unsigned char *pixels;
    int width;
    int height;
    int levels;
    void *result;
    int active;
};
static CRITICAL_SECTION g_gfx_lock;
static volatile LONG g_gfx_lock_init;
static HANDLE g_gfx_event;
static struct gfx_tex_request g_gfx_request;

static void ensure_gfx_lock(void)
{
    if (InterlockedCompareExchange(&g_gfx_lock_init, 1, 0) == 0)
    {
        InitializeCriticalSection(&g_gfx_lock);
        g_gfx_event = CreateEventW(NULL, FALSE, FALSE, NULL);
        InterlockedExchange(&g_gfx_lock_init, 2);
        return;
    }
    while (InterlockedCompareExchange(&g_gfx_lock_init, 2, 2) != 2) Sleep(0);
}

static void process_pending_texture(IDirect3DDevice9 *device)
{
    const unsigned char *pixels;
    int width, height, levels, y;
    IDirect3DTexture9 *tex = NULL;
    HRESULT hr;
    D3DLOCKED_RECT lr;

    if (!device || InterlockedCompareExchange(&g_gfx_lock_init, 2, 2) != 2) return;
    EnterCriticalSection(&g_gfx_lock);
    if (!g_gfx_request.active)
    {
        LeaveCriticalSection(&g_gfx_lock);
        return;
    }
    pixels = g_gfx_request.pixels;
    width = g_gfx_request.width;
    height = g_gfx_request.height;
    levels = g_gfx_request.levels;
    LeaveCriticalSection(&g_gfx_lock);

    hr = device->CreateTexture((UINT)width, (UINT)height, (UINT)levels, 0,
                               D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex, NULL);
    if (SUCCEEDED(hr) && tex)
    {
        ZeroMemory(&lr, sizeof(lr));
        if (SUCCEEDED(tex->LockRect(0, &lr, NULL, 0)))
        {
            for (y = 0; y < height; y++)
            {
                memcpy((unsigned char *)lr.pBits + (size_t)y * lr.Pitch,
                       pixels + (size_t)y * width * 4, (size_t)width * 4);
            }
            tex->UnlockRect(0);
            overlay_logf("mw3toolkit: gfx: created texture %dx%d levels=%d -> %p",
                         width, height, levels, (void *)tex);
        }
        else
        {
            overlay_logf("mw3toolkit: gfx: texture LockRect failed hr=0x%08lx", (unsigned long)hr);
            tex->Release();
            tex = NULL;
        }
    }
    else
    {
        overlay_logf("mw3toolkit: gfx: CreateTexture %dx%d failed hr=0x%08lx",
                     width, height, (unsigned long)hr);
    }

    EnterCriticalSection(&g_gfx_lock);
    g_gfx_request.result = tex;
    g_gfx_request.active = 0;
    LeaveCriticalSection(&g_gfx_lock);
    if (g_gfx_event) SetEvent(g_gfx_event);
}

extern "C" void *mw3toolkit_gfx_create_texture_bgra(const unsigned char *pixels,
                                                     int width, int height, int levels)
{
    void *result = NULL;
    DWORD wait_result;

    if (!pixels || width <= 0 || height <= 0 || width > 4096 || height > 4096 ||
        levels <= 0 || levels > 16)
        return NULL;
    if (!g_overlay_device || !g_device_hooked) return NULL;
    ensure_gfx_lock();
    if (!g_gfx_event) return NULL;

    EnterCriticalSection(&g_gfx_lock);
    if (g_gfx_request.active)
    {
        LeaveCriticalSection(&g_gfx_lock);
        return NULL;
    }
    g_gfx_request.pixels = pixels;
    g_gfx_request.width = width;
    g_gfx_request.height = height;
    g_gfx_request.levels = levels;
    g_gfx_request.result = NULL;
    g_gfx_request.active = 1;
    ResetEvent(g_gfx_event);
    LeaveCriticalSection(&g_gfx_lock);

    wait_result = WaitForSingleObject(g_gfx_event, 2000);
    EnterCriticalSection(&g_gfx_lock);
    if (wait_result == WAIT_OBJECT_0 && !g_gfx_request.active)
        result = g_gfx_request.result;
    else
        overlay_logf("mw3toolkit: gfx: texture creation timed out waiting for render thread");
    LeaveCriticalSection(&g_gfx_lock);
    return result;
}

static LRESULT CALLBACK overlay_wndproc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
static HRESULT STDMETHODCALLTYPE hook_Reset(IDirect3DDevice9 *device, D3DPRESENT_PARAMETERS *params);
static void overlay_logf(const char *fmt, ...);

static void overlay_log(const char *text)
{
    mw3toolkit_log_str(text);
}

static void overlay_logf(const char *fmt, ...)
{
    char buf[768];
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > 0) overlay_log(buf);
}

static BOOL CALLBACK find_window_proc(HWND hwnd, LPARAM lparam)
{
    DWORD pid = 0;
    HWND *out = (HWND *)lparam;
    WCHAR cls[64];

    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != GetCurrentProcessId() || !IsWindowVisible(hwnd)) return TRUE;
    cls[0] = 0;
    GetClassNameW(hwnd, cls, sizeof(cls) / sizeof(cls[0]));
    /* Ignore Wine/Proton helper windows; prefer the game's own window. */
    if (cls[0] && _wcsicmp(cls, L"IME") == 0) return TRUE;
    *out = hwnd;
    return FALSE;
}

static HWND find_game_window(void)
{
    HWND hwnd = NULL;
    EnumWindows(find_window_proc, (LPARAM)&hwnd);
    if (!hwnd) hwnd = GetActiveWindow();
    if (!hwnd) hwnd = GetForegroundWindow();
    return hwnd;
}

static void restore_window_subclass(void)
{
    if (g_subclassed && g_overlay_hwnd && IsWindow(g_overlay_hwnd))
    {
        LONG_PTR cur = GetWindowLongPtrW(g_overlay_hwnd, GWLP_WNDPROC);
        if (cur == (LONG_PTR)overlay_wndproc && g_orig_wndproc)
            SetWindowLongPtrW(g_overlay_hwnd, GWLP_WNDPROC, (LONG_PTR)g_orig_wndproc);
    }
    g_subclassed = false;
    g_orig_wndproc = NULL;
}

static void ensure_window_subclass(HWND hwnd)
{
    LONG_PTR cur;

    if (!hwnd) return;
    if (g_subclassed && g_overlay_hwnd == hwnd) return;
    if (g_subclassed) restore_window_subclass();
    g_overlay_hwnd = hwnd;
    overlay_logf("mw3toolkit: overlay: subclassing hwnd=%p", hwnd);
    cur = GetWindowLongPtrW(hwnd, GWLP_WNDPROC);
    if (cur && cur != (LONG_PTR)overlay_wndproc)
    {
        g_orig_wndproc = (WNDPROC)SetWindowLongPtrW(hwnd, GWLP_WNDPROC,
                                                    (LONG_PTR)overlay_wndproc);
        if (g_orig_wndproc)
        {
            g_subclassed = true;
            overlay_logf("mw3toolkit: overlay: subclass old proc=%p new=%p", (void *)cur,
                         (void *)g_orig_wndproc);
        }
    }
}

static void init_imgui(IDirect3DDevice9 *device)
{
    ImGuiIO *io;
    ImGuiStyle *style;

    if (g_imgui_ready) return;
    if (!g_overlay_hwnd) g_overlay_hwnd = g_game_hwnd ? g_game_hwnd : find_game_window();
    if (!g_overlay_hwnd)
    {
        if (!g_overlay_logged) { overlay_log("mw3toolkit: overlay: no game window found"); g_overlay_logged = true; }
        return;
    }

    overlay_log("mw3toolkit: overlay: init_imgui begin");
    ImGui::CreateContext();
    io = &ImGui::GetIO();
    io->IniFilename = NULL;
    io->LogFilename = NULL;
    io->ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io->Fonts->AddFontDefault();
    io->FontGlobalScale = 1.5f;
    style = &ImGui::GetStyle();
    style->ScaleAllSizes(1.5f);
    style->WindowRounding = 5.0f;
    style->FrameRounding = 3.0f;
    style->WindowBorderSize = 1.0f;
    style->Colors[ImGuiCol_WindowBg] = ImVec4(0.05f, 0.06f, 0.08f, 0.92f);
    style->Colors[ImGuiCol_TitleBg] = ImVec4(0.10f, 0.12f, 0.16f, 0.95f);
    style->Colors[ImGuiCol_TitleBgActive] = ImVec4(0.14f, 0.22f, 0.32f, 0.98f);

    overlay_log("mw3toolkit: overlay: ImGui_ImplWin32_Init");
    ImGui_ImplWin32_Init(g_overlay_hwnd);
    overlay_log("mw3toolkit: overlay: ImGui_ImplDX9_Init");
    ImGui_ImplDX9_Init(device);
    g_imgui_ready = true;
    g_overlay_logged = false;
    overlay_log("mw3toolkit: overlay ready (ImGui D3D9 EndScene; Insert toggles menu)");
}

static void set_menu_open(IDirect3DDevice9 *device, int open)
{
    if (open)
    {
        if (g_menu_open) return;
        if (!g_imgui_ready) init_imgui(device);
        if (!g_imgui_ready || !g_overlay_hwnd)
        {
            overlay_log("mw3toolkit: overlay: menu unavailable (no game window/ImGui)");
            return;
        }
        ensure_window_subclass(g_overlay_hwnd);
        g_menu_open = true;
        ClipCursor(NULL);
        ImGui::GetIO().MouseDrawCursor = true;
        overlay_log("mw3toolkit: overlay menu opened");
    }
    else
    {
        if (!g_menu_open) return;
        g_menu_open = false;
        if (g_imgui_ready)
            ImGui::GetIO().MouseDrawCursor = false;
        if (g_overlay_hwnd && GetCapture() == g_overlay_hwnd)
            ReleaseCapture();
        restore_window_subclass();
        overlay_log("mw3toolkit: overlay menu closed");
    }
}

static void poll_menu_key(IDirect3DDevice9 *device)
{
    int down = (GetAsyncKeyState(VK_INSERT) & 0x8000) != 0;

    if (down && !g_insert_down)
    {
        HWND fg = GetForegroundWindow();
        HWND target = g_game_hwnd ? g_game_hwnd : g_overlay_hwnd;
        if (!fg || !target ||
            GetAncestor(fg, GA_ROOT) == GetAncestor(target, GA_ROOT))
            set_menu_open(device, !g_menu_open);
    }
    g_insert_down = down;
}

static HRESULT STDMETHODCALLTYPE hook_EndScene(IDirect3DDevice9 *device)
{
    process_pending_texture(device);
    if (!g_frame_rendered)
    {
        g_frame_rendered = 1;
        overlay_log("mw3toolkit: overlay: first EndScene reached");
    }

    /* Do not subclass the window or initialize ImGui until the menu is
     * requested.  This keeps the game's normal window/input handling
     * completely untouched during normal play (including map loads). */
    poll_menu_key(device);

    if (!g_menu_open || !g_imgui_ready)
        return g_real_EndScene ? g_real_EndScene(device) : D3D_OK;

    if (g_menu_open)
    {
        ImGuiIO *io;

        ClipCursor(NULL);
        ImGui_ImplDX9_NewFrame();
        ImGui_ImplWin32_NewFrame();
        io = &ImGui::GetIO();
        io->MouseDrawCursor = true;
        ImGui::NewFrame();

        {
            struct mw3_config cfg, orig;
            char text[256];

            mw3toolkit_get_config(&orig);
            cfg = orig;

            ImGui::SetNextWindowPos(ImVec2(80.0f, 80.0f), ImGuiCond_FirstUseEver);
            ImGui::SetNextWindowSize(ImVec2(640.0f, 700.0f), ImGuiCond_FirstUseEver);
            ImGui::Begin("MW3 2011 Toolkit - " MW3TOOLKIT_EDITION " Edition  (Insert: toggle)");

            ImGui::TextDisabled("Version " MW3TOOLKIT_VERSION);
            ImGui::TextUnformatted("Changes apply live. Save writes mw3toolkit.ini and mod configs.");
            ImGui::SeparatorText("Performance / View");

            ImGui::SliderInt("Max FPS (0 = off)", &cfg.fps, 0, 300);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("com_maxfps target. 0 disables the forced limit.");

            {
                bool enabled = cfg.fov > 0.0f;
                if (ImGui::Checkbox("World FOV override", &enabled))
                    cfg.fov = enabled ? 105.0f : 0.0f;
                if (enabled)
                {
                    int value = (int)(cfg.fov + 0.5f);
                    if (ImGui::SliderInt("World FOV", &value, 65, 140, "%d deg"))
                        cfg.fov = (float)value;
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("cg_fov, horizontal degrees. 0 disables.");
                }
            }

            {
                int value = (int)(cfg.weapon_fov + 0.5f);
                if (ImGui::SliderInt("Weapon FOV", &value, 0, 140, "%d deg"))
                    cfg.weapon_fov = (float)value;
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Separate viewmodel FOV. 0 = follow world FOV.\n"
                                      "65 = stock viewmodel, 80 = moderate, lower = bigger/closer gun.");
            }

            ImGui::SliderFloat("Mouse sensitivity", &cfg.sens_scale, 0.0f, 1.0f, "%.2fx");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Scales m_yaw / m_pitch from their stock 0.022 default.\n"
                                  "0.10 = 10%% of stock turn speed, 0 disables.");

            {
                int value = cfg.aniso;
                if (ImGui::SliderInt("Anisotropic filtering", &value, 0, 16, "%dx"))
                    cfg.aniso = value;
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Forces r_texFilterAnisoMax and r_texFilterAnisoMin.\n"
                                      "0 = restore game defaults (4x/1x); 16 = 16x.\n"
                                      "May take effect on the next map load.");
            }

            {
                bool enabled = cfg.ultrawide != 0;
                if (ImGui::Checkbox("Ultrawide aspect fix (auto > 16:9)", &enabled))
                    cfg.ultrawide = enabled ? 1 : 0;
            }
            {
                bool manual = cfg.aspect_override > 0.0f;
                if (ImGui::Checkbox("Manual aspect override", &manual))
                    cfg.aspect_override = manual ? 2.3888889f : 0.0f;
                if (manual)
                {
                    ImGui::SliderFloat("Aspect ratio", &cfg.aspect_override, 1.0f, 3.55f, "%.4f");
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("Example: 2.3889 for 3440x1440 (21:9).");
                }
            }

            mw3toolkit_mods_draw_ui();

            {
                bool enabled = cfg.debug != 0;
                if (ImGui::Checkbox("Debug log", &enabled))
                    cfg.debug = enabled ? 1 : 0;
                ImGui::BeginDisabled(!enabled);
                bool verbose = cfg.log_verbose != 0;
                if (ImGui::Checkbox("Verbose log", &verbose))
                    cfg.log_verbose = verbose ? 1 : 0;
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Adds verbose FOV/sensitivity/domain details to mw3toolkit.log.");
            }

            if (memcmp(&cfg, &orig, sizeof(cfg)) != 0)
                mw3toolkit_set_config(&cfg);

            ImGui::Separator();
            if (ImGui::Button("Save to mw3toolkit.ini"))
            {
                int ok = mw3toolkit_save_config_to_ini();
                mw3toolkit_mods_save_configs();
                g_save_notice_ok = ok;
                g_save_notice_until = ImGui::GetTime() + 2.5;
                overlay_log(ok ? "mw3toolkit: overlay saved mw3toolkit.ini and mod configs\n"
                               : "mw3toolkit: overlay failed to save mw3toolkit.ini\n");
            }
            ImGui::SameLine();
            if (ImGui::Button("Reload from mw3toolkit.ini"))
            {
                g_reload_notice_ok = mw3toolkit_reload_config_from_ini();
                mw3toolkit_mods_reload_configs();
                g_reload_notice_until = ImGui::GetTime() + 2.5;
            }
            ImGui::SameLine();
            if (ImGui::Button("Defaults"))
            {
                cfg.fps = 144;
                cfg.fov = 105.0f;
                cfg.weapon_fov = 80.0f;
                cfg.sens_scale = 0.1f;
                cfg.ultrawide = 1;
                cfg.aspect_override = 0.0f;
                cfg.aniso = 16;
                cfg.debug = 0;
                cfg.log_verbose = 0;
                mw3toolkit_set_config(&cfg);
                mw3toolkit_mods_reset_defaults();
            }

            if (ImGui::GetTime() < g_save_notice_until)
            {
                snprintf(text, sizeof(text), "%s", g_save_notice_ok ? "Saved mw3toolkit.ini." : "Save failed.");
                ImGui::TextColored(g_save_notice_ok ? ImVec4(0.5f, 1.0f, 0.5f, 1.0f)
                                                    : ImVec4(1.0f, 0.4f, 0.4f, 1.0f),
                                   "%s", text);
            }
            if (ImGui::GetTime() < g_reload_notice_until)
            {
                snprintf(text, sizeof(text), "%s", g_reload_notice_ok ? "Reloaded mw3toolkit.ini."
                                                                      : "mw3toolkit.ini not found.");
                ImGui::TextColored(g_reload_notice_ok ? ImVec4(0.5f, 1.0f, 0.5f, 1.0f)
                                                      : ImVec4(1.0f, 0.6f, 0.3f, 1.0f),
                                   "%s", text);
            }

            ImGui::SeparatorText("Online fix");
            ImGui::TextWrapped("winhttp ReplyReceived state fix is active. "
                               "Overlay / memory patches are intended for the single-player listing only.");

            ImGui::End();
        }

        ImGui::Render();
        ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
    }

    return g_real_EndScene ? g_real_EndScene(device) : D3D_OK;
}

static void install_device_hooks(IDirect3DDevice9 *device)
{
    void **orig;

    if (!device) return;
    orig = *(void ***)device;
    if (!orig) return;

    if (orig != g_patched_device_vtable)
    {
        DWORD old_protect;
        overlay_logf("mw3toolkit: overlay: install_device_hooks device=%p vtable=%p", device, orig);
        memcpy(g_device_vtable, orig, sizeof(g_device_vtable));
        g_real_Reset = (ResetFn)orig[DEV9_IDX_RESET];
        g_real_EndScene = (EndSceneFn)orig[DEV9_IDX_ENDSCENE];
        if (VirtualProtect(orig, DEV9_VTBL_COUNT * sizeof(void *), PAGE_EXECUTE_READWRITE, &old_protect))
        {
            orig[DEV9_IDX_RESET] = (void *)hook_Reset;
            orig[DEV9_IDX_ENDSCENE] = (void *)hook_EndScene;
            VirtualProtect(orig, DEV9_VTBL_COUNT * sizeof(void *), old_protect, &old_protect);
            FlushInstructionCache(GetCurrentProcess(), orig, DEV9_VTBL_COUNT * sizeof(void *));
            g_patched_device_vtable = orig;
            g_device_hooked = true;
            overlay_logf("mw3toolkit: overlay: device vtable %p patched in place (Reset %p -> %p, EndScene %p -> %p)",
                         (void *)orig, (void *)g_real_Reset, (void *)hook_Reset,
                         (void *)g_real_EndScene, (void *)hook_EndScene);
        }
        else
        {
            overlay_logf("mw3toolkit: overlay: ERROR VirtualProtect failed on device vtable %p (err=%lu)",
                         (void *)orig, GetLastError());
        }
    }
    g_overlay_device = device;
}

static HRESULT STDMETHODCALLTYPE hook_Reset(IDirect3DDevice9 *device, D3DPRESENT_PARAMETERS *params)
{
    HRESULT hr;

    if (g_imgui_ready)
        ImGui_ImplDX9_InvalidateDeviceObjects();
    hr = g_real_Reset ? g_real_Reset(device, params) : D3D_OK;
    return hr;
}

/* IDirect3D9 method logging wrappers.  We patch the original d3d9.dll vtable
 * in place (rather than pointing the object at a copy in our DLL) and log the
 * first few calls of each method so a startup crash is easy to pinpoint. */
typedef HRESULT (STDMETHODCALLTYPE *F9_QueryInterface)(IDirect3D9 *, REFIID, void **);
typedef ULONG (STDMETHODCALLTYPE *F9_AddRef)(IDirect3D9 *);
typedef ULONG (STDMETHODCALLTYPE *F9_Release)(IDirect3D9 *);
typedef HRESULT (STDMETHODCALLTYPE *F9_RegisterSoftwareDevice)(IDirect3D9 *, void *);
typedef UINT (STDMETHODCALLTYPE *F9_GetAdapterCount)(IDirect3D9 *);
typedef HRESULT (STDMETHODCALLTYPE *F9_GetAdapterIdentifier)(IDirect3D9 *, UINT, DWORD, D3DADAPTER_IDENTIFIER9 *);
typedef UINT (STDMETHODCALLTYPE *F9_GetAdapterModeCount)(IDirect3D9 *, UINT, D3DFORMAT);
typedef HRESULT (STDMETHODCALLTYPE *F9_EnumAdapterModes)(IDirect3D9 *, UINT, D3DFORMAT, UINT, D3DDISPLAYMODE *);
typedef HRESULT (STDMETHODCALLTYPE *F9_GetAdapterDisplayMode)(IDirect3D9 *, UINT, D3DDISPLAYMODE *);
typedef HRESULT (STDMETHODCALLTYPE *F9_CheckDeviceType)(IDirect3D9 *, UINT, D3DDEVTYPE, D3DFORMAT, D3DFORMAT, BOOL);
typedef HRESULT (STDMETHODCALLTYPE *F9_CheckDeviceFormat)(IDirect3D9 *, UINT, D3DDEVTYPE, D3DFORMAT, DWORD, D3DRESOURCETYPE, D3DFORMAT);
typedef HRESULT (STDMETHODCALLTYPE *F9_CheckDeviceMultiSampleType)(IDirect3D9 *, UINT, D3DDEVTYPE, D3DFORMAT, BOOL, D3DMULTISAMPLE_TYPE, DWORD *);
typedef HRESULT (STDMETHODCALLTYPE *F9_CheckDepthStencilMatch)(IDirect3D9 *, UINT, D3DDEVTYPE, D3DFORMAT, D3DFORMAT, D3DFORMAT);
typedef HRESULT (STDMETHODCALLTYPE *F9_CheckDeviceFormatConversion)(IDirect3D9 *, UINT, D3DDEVTYPE, D3DFORMAT, D3DFORMAT);
typedef HRESULT (STDMETHODCALLTYPE *F9_GetDeviceCaps)(IDirect3D9 *, UINT, D3DDEVTYPE, D3DCAPS9 *);
typedef HMONITOR (STDMETHODCALLTYPE *F9_GetAdapterMonitor)(IDirect3D9 *, UINT);

#define LOG9(name) do { static LONG _n; if (InterlockedIncrement(&_n) <= 3) overlay_log("mw3toolkit: overlay: IDirect3D9::" name " called"); } while (0)

static HRESULT STDMETHODCALLTYPE hook9_QueryInterface(IDirect3D9 *s, REFIID i, void **o)
{ LOG9("QueryInterface"); return ((F9_QueryInterface)g_d3d9_orig_vtable[0])(s, i, o); }
static ULONG STDMETHODCALLTYPE hook9_AddRef(IDirect3D9 *s)
{ LOG9("AddRef"); return ((F9_AddRef)g_d3d9_orig_vtable[1])(s); }
static ULONG STDMETHODCALLTYPE hook9_Release(IDirect3D9 *s)
{ LOG9("Release"); return ((F9_Release)g_d3d9_orig_vtable[2])(s); }
static HRESULT STDMETHODCALLTYPE hook9_RegisterSoftwareDevice(IDirect3D9 *s, void *p)
{ LOG9("RegisterSoftwareDevice"); return ((F9_RegisterSoftwareDevice)g_d3d9_orig_vtable[3])(s, p); }
static UINT STDMETHODCALLTYPE hook9_GetAdapterCount(IDirect3D9 *s)
{ LOG9("GetAdapterCount"); return ((F9_GetAdapterCount)g_d3d9_orig_vtable[4])(s); }
static HRESULT STDMETHODCALLTYPE hook9_GetAdapterIdentifier(IDirect3D9 *s, UINT a, DWORD f, D3DADAPTER_IDENTIFIER9 *p)
{ LOG9("GetAdapterIdentifier"); return ((F9_GetAdapterIdentifier)g_d3d9_orig_vtable[5])(s, a, f, p); }
static UINT STDMETHODCALLTYPE hook9_GetAdapterModeCount(IDirect3D9 *s, UINT a, D3DFORMAT f)
{ LOG9("GetAdapterModeCount"); return ((F9_GetAdapterModeCount)g_d3d9_orig_vtable[6])(s, a, f); }
static HRESULT STDMETHODCALLTYPE hook9_EnumAdapterModes(IDirect3D9 *s, UINT a, D3DFORMAT f, UINT m, D3DDISPLAYMODE *p)
{ LOG9("EnumAdapterModes"); return ((F9_EnumAdapterModes)g_d3d9_orig_vtable[7])(s, a, f, m, p); }
static HRESULT STDMETHODCALLTYPE hook9_GetAdapterDisplayMode(IDirect3D9 *s, UINT a, D3DDISPLAYMODE *p)
{ LOG9("GetAdapterDisplayMode"); return ((F9_GetAdapterDisplayMode)g_d3d9_orig_vtable[8])(s, a, p); }
static HRESULT STDMETHODCALLTYPE hook9_CheckDeviceType(IDirect3D9 *s, UINT a, D3DDEVTYPE d, D3DFORMAT f1, D3DFORMAT f2, BOOL b)
{ LOG9("CheckDeviceType"); return ((F9_CheckDeviceType)g_d3d9_orig_vtable[9])(s, a, d, f1, f2, b); }
static HRESULT STDMETHODCALLTYPE hook9_CheckDeviceFormat(IDirect3D9 *s, UINT a, D3DDEVTYPE d, D3DFORMAT af, DWORD u, D3DRESOURCETYPE r, D3DFORMAT f)
{ LOG9("CheckDeviceFormat"); return ((F9_CheckDeviceFormat)g_d3d9_orig_vtable[10])(s, a, d, af, u, r, f); }
static HRESULT STDMETHODCALLTYPE hook9_CheckDeviceMultiSampleType(IDirect3D9 *s, UINT a, D3DDEVTYPE d, D3DFORMAT f, BOOL w, D3DMULTISAMPLE_TYPE m, DWORD *q)
{ LOG9("CheckDeviceMultiSampleType"); return ((F9_CheckDeviceMultiSampleType)g_d3d9_orig_vtable[11])(s, a, d, f, w, m, q); }
static HRESULT STDMETHODCALLTYPE hook9_CheckDepthStencilMatch(IDirect3D9 *s, UINT a, D3DDEVTYPE d, D3DFORMAT af, D3DFORMAT rf, D3DFORMAT df)
{ LOG9("CheckDepthStencilMatch"); return ((F9_CheckDepthStencilMatch)g_d3d9_orig_vtable[12])(s, a, d, af, rf, df); }
static HRESULT STDMETHODCALLTYPE hook9_CheckDeviceFormatConversion(IDirect3D9 *s, UINT a, D3DDEVTYPE d, D3DFORMAT sf, D3DFORMAT tf)
{ LOG9("CheckDeviceFormatConversion"); return ((F9_CheckDeviceFormatConversion)g_d3d9_orig_vtable[13])(s, a, d, sf, tf); }
static HRESULT STDMETHODCALLTYPE hook9_GetDeviceCaps(IDirect3D9 *s, UINT a, D3DDEVTYPE d, D3DCAPS9 *p)
{ LOG9("GetDeviceCaps"); return ((F9_GetDeviceCaps)g_d3d9_orig_vtable[14])(s, a, d, p); }
static HMONITOR STDMETHODCALLTYPE hook9_GetAdapterMonitor(IDirect3D9 *s, UINT a)
{ LOG9("GetAdapterMonitor"); return ((F9_GetAdapterMonitor)g_d3d9_orig_vtable[15])(s, a); }

static HRESULT STDMETHODCALLTYPE hook_CreateDevice(IDirect3D9 *self, UINT adapter,
                                                   D3DDEVTYPE type, HWND focus_hwnd,
                                                   DWORD flags, D3DPRESENT_PARAMETERS *params,
                                                   IDirect3DDevice9 **out_device)
{
    HRESULT hr;

    overlay_logf("mw3toolkit: overlay: hook_CreateDevice entered self=%p focus=%p", self, focus_hwnd);
    if (!g_real_CreateDevice)
    {
        overlay_log("mw3toolkit: overlay: ERROR no original CreateDevice");
        return D3DERR_INVALIDCALL;
    }
    hr = g_real_CreateDevice(self, adapter, type, focus_hwnd, flags, params, out_device);
    overlay_logf("mw3toolkit: overlay: hook_CreateDevice returned hr=0x%08lx out=%p", (unsigned long)hr,
                 out_device ? *out_device : NULL);
    if (SUCCEEDED(hr) && out_device && *out_device)
    {
        HWND hwnd = (params && params->hDeviceWindow) ? params->hDeviceWindow : focus_hwnd;
        if (hwnd) g_game_hwnd = hwnd;
        install_device_hooks(*out_device);
        InterlockedExchange(&g_device_created, 1);
        if (!g_overlay_logged)
        {
            overlay_log("mw3toolkit: overlay: D3D9 device created, EndScene hooked");
            g_overlay_logged = true;
        }
    }
    return hr;
}

static IDirect3D9 *WINAPI hook_Direct3DCreate9(UINT sdk)
{
    IDirect3D9 *d3d;
    void **orig;

    overlay_logf("mw3toolkit: overlay: hook_Direct3DCreate9 entered sdk=%u real=%p", sdk,
                 (void *)g_real_Create9);
    if (!g_real_Create9) return NULL;
    d3d = g_real_Create9(sdk);
    overlay_logf("mw3toolkit: overlay: hook_Direct3DCreate9 real returned d3d=%p", d3d);
    if (!d3d) return NULL;
    orig = *(void ***)d3d;
    if (orig && orig != g_patched_d3d9_vtable)
    {
        DWORD old_protect;
        memcpy(g_d3d9_orig_vtable, orig, sizeof(g_d3d9_orig_vtable));
        g_real_CreateDevice = (CreateDeviceFn)orig[D3D9_IDX_CREATEDEVICE];
        if (VirtualProtect(orig, D3D9_VTBL_COUNT * sizeof(void *), PAGE_EXECUTE_READWRITE, &old_protect))
        {
            orig[0] = (void *)hook9_QueryInterface;
            orig[1] = (void *)hook9_AddRef;
            orig[2] = (void *)hook9_Release;
            orig[3] = (void *)hook9_RegisterSoftwareDevice;
            orig[4] = (void *)hook9_GetAdapterCount;
            orig[5] = (void *)hook9_GetAdapterIdentifier;
            orig[6] = (void *)hook9_GetAdapterModeCount;
            orig[7] = (void *)hook9_EnumAdapterModes;
            orig[8] = (void *)hook9_GetAdapterDisplayMode;
            orig[9] = (void *)hook9_CheckDeviceType;
            orig[10] = (void *)hook9_CheckDeviceFormat;
            orig[11] = (void *)hook9_CheckDeviceMultiSampleType;
            orig[12] = (void *)hook9_CheckDepthStencilMatch;
            orig[13] = (void *)hook9_CheckDeviceFormatConversion;
            orig[14] = (void *)hook9_GetDeviceCaps;
            orig[15] = (void *)hook9_GetAdapterMonitor;
            orig[D3D9_IDX_CREATEDEVICE] = (void *)hook_CreateDevice;
            VirtualProtect(orig, D3D9_VTBL_COUNT * sizeof(void *), old_protect, &old_protect);
            FlushInstructionCache(GetCurrentProcess(), orig, D3D9_VTBL_COUNT * sizeof(void *));
            g_patched_d3d9_vtable = orig;
            overlay_logf("mw3toolkit: overlay: d3d9 vtable %p patched in place (CreateDevice %p -> %p)",
                         (void *)orig, (void *)g_real_CreateDevice, (void *)hook_CreateDevice);
        }
        else
        {
            overlay_logf("mw3toolkit: overlay: ERROR VirtualProtect failed on d3d9 vtable %p (err=%lu)",
                         (void *)orig, GetLastError());
        }
    }
    return d3d;
}

static LRESULT CALLBACK overlay_wndproc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    if (g_menu_open)
    {
        if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wparam, lparam))
            return 0;
        /* While the menu is open, keep game input from moving the player/camera. */
        if ((msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) ||
            (msg >= WM_KEYFIRST && msg <= WM_KEYLAST) ||
            msg == WM_INPUT || msg == WM_CHAR)
            return 0;
    }

    if (g_orig_wndproc)
        return CallWindowProcW(g_orig_wndproc, hwnd, msg, wparam, lparam);
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

static int rel32_fits(const void *from, const void *to)
{
    intptr_t d = (const BYTE *)to - ((const BYTE *)from + 5);
    return d > -0x70000000 && d < 0x70000000;
}

static BYTE *alloc_near_code(BYTE *site, size_t size)
{
    SYSTEM_INFO si;
    uintptr_t base, gran, off;
    void *p;

    GetSystemInfo(&si);
    gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    base = ((uintptr_t)site + gran - 1) & ~(gran - 1);
    for (off = 0x10000; off < 0x70000000; off += 0x100000)
    {
        p = VirtualAlloc((void *)(base + off), size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) { if (rel32_fits(site, p)) return (BYTE *)p; VirtualFree(p, 0, MEM_RELEASE); }
        if (base > off)
        {
            p = VirtualAlloc((void *)((base - off) & ~(gran - 1)), size,
                             MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
            if (p) { if (rel32_fits(site, p)) return (BYTE *)p; VirtualFree(p, 0, MEM_RELEASE); }
        }
    }
    return NULL;
}

int mw3toolkit_overlay_game_ready(void)
{
    if (g_device_hooked)
        return (g_device_created != 0 && g_frame_rendered != 0) ? 1 : 0;
    return g_device_created != 0 ? 1 : 0;
}

int mw3toolkit_overlay_early_init(void)
{
    wchar_t exe_path[1024];
    wchar_t *name;
    BYTE *base;
    IMAGE_DOS_HEADER *dos;
    IMAGE_NT_HEADERS *nt;
    IMAGE_DATA_DIRECTORY *imp_dir;
    IMAGE_IMPORT_DESCRIPTOR *desc;
    DWORD old_protect;
    IMAGE_SECTION_HEADER *sec;

    exe_path[0] = 0;
    GetModuleFileNameW(NULL, exe_path, sizeof(exe_path) / sizeof(exe_path[0]));
    name = wcsrchr(exe_path, L'\\');
    if (!name) name = wcsrchr(exe_path, L'/');
    name = name ? name + 1 : exe_path;
    if (_wcsicmp(name, L"iw5sp.exe") != 0 && _wcsicmp(name, L"iw5mp.exe") != 0)
        return -1;

    base = (BYTE *)GetModuleHandleW(NULL);
    if (!base) return 0;
    dos = (IMAGE_DOS_HEADER *)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return 0;
    imp_dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!imp_dir->VirtualAddress) return 0;
    desc = (IMAGE_IMPORT_DESCRIPTOR *)(base + imp_dir->VirtualAddress);

    for (; desc->Name; desc++)
    {
        const char *dll = (const char *)(base + desc->Name);
        IMAGE_THUNK_DATA *lookup;
        IMAGE_THUNK_DATA *iat;
        DWORD i;

        if (_stricmp(dll, "d3d9.dll") != 0) continue;
        lookup = (IMAGE_THUNK_DATA *)(base + (desc->OriginalFirstThunk ? desc->OriginalFirstThunk
                                                                       : desc->FirstThunk));
        iat = (IMAGE_THUNK_DATA *)(base + desc->FirstThunk);
        for (i = 0; lookup[i].u1.Function; i++)
        {
            IMAGE_IMPORT_BY_NAME *ibn;
            BYTE *thunk = NULL, *tramp;
            DWORD text_rva = 0, text_size = 0;
            int32_t rel;
            DWORD si;

            if (IMAGE_SNAP_BY_ORDINAL(lookup[i].u1.Ordinal)) continue;
            ibn = (IMAGE_IMPORT_BY_NAME *)(base + (DWORD)lookup[i].u1.AddressOfData);
            if (strcmp((const char *)ibn->Name, "Direct3DCreate9") != 0) continue;

            g_real_Create9 = (Direct3DCreate9Fn)(uintptr_t)iat[i].u1.Function;
            overlay_logf("mw3toolkit: overlay: early init: Direct3DCreate9 IAT=%p real=%p",
                         (void *)&iat[i], (void *)g_real_Create9);

            /* Find the game's import thunk: ff 25 <rel32> -> &IAT[i].
             * Hooking the thunk keeps the game's import table untouched. */
            sec = IMAGE_FIRST_SECTION(nt);
            for (si = 0; si < nt->FileHeader.NumberOfSections; si++, sec++)
            {
                if (!memcmp(sec->Name, ".text", 5))
                {
                    text_rva = sec->VirtualAddress;
                    text_size = sec->Misc.VirtualSize;
                    break;
                }
            }
            if (text_size > 6)
            {
                BYTE *p = base + text_rva;
                BYTE *end = p + text_size - 6;
                for (; p <= end; p++)
                {
                    if (p[0] == 0xFF && p[1] == 0x25)
                    {
                        int32_t d = *(int32_t *)(p + 2);
                        if (p + 6 + d == (BYTE *)&iat[i])
                        {
                            thunk = p;
                            break;
                        }
                    }
                }
            }

            if (thunk)
            {
                tramp = alloc_near_code(thunk, 0x1000);
                if (tramp && rel32_fits(thunk, tramp))
                {
                    uint64_t dst = (uint64_t)(uintptr_t)&hook_Direct3DCreate9;
                    tramp[0] = 0x48; tramp[1] = 0xB8;
                    memcpy(tramp + 2, &dst, 8);
                    tramp[10] = 0xFF; tramp[11] = 0xE0;
                    if (VirtualProtect(thunk, 6, PAGE_EXECUTE_READWRITE, &old_protect))
                    {
                        thunk[0] = 0xE9;
                        rel = (int32_t)(tramp - (thunk + 5));
                        memcpy(thunk + 1, &rel, 4);
                        thunk[5] = 0x90;
                        VirtualProtect(thunk, 6, old_protect, &old_protect);
                        FlushInstructionCache(GetCurrentProcess(), thunk, 6);
                        overlay_logf("mw3toolkit: overlay: Direct3DCreate9 thunk %p patched (tramp %p)",
                                     thunk, tramp);
                        return 1;
                    }
                }
                overlay_log("mw3toolkit: overlay: WARNING: could not allocate/patch Direct3DCreate9 thunk");
            }

            /* Fallback: patch the IAT entry directly. */
            if (VirtualProtect(&iat[i], sizeof(void *), PAGE_READWRITE, &old_protect))
            {
                iat[i].u1.Function = (ULONG_PTR)(uintptr_t)&hook_Direct3DCreate9;
                VirtualProtect(&iat[i], sizeof(void *), old_protect, &old_protect);
                FlushInstructionCache(GetCurrentProcess(), &iat[i], sizeof(void *));
                overlay_log("mw3toolkit: overlay: Direct3DCreate9 IAT patched (fallback)");
                return 1;
            }
            return 0;
        }
    }
    overlay_log("mw3toolkit: overlay: Direct3DCreate9 not found in imports");
    return 0;
}

/* ---- Host UI API for external mods (see mw3toolkit_ui.h) ---- */
extern "C" {

void mw3toolkit_ui_separator_text(const char *label)
{
    ImGui::SeparatorText(label ? label : "");
}

void mw3toolkit_ui_text(const char *text)
{
    ImGui::TextUnformatted(text ? text : "");
}

void mw3toolkit_ui_text_disabled(const char *text)
{
    ImGui::TextDisabled("%s", text ? text : "");
}

void mw3toolkit_ui_text_wrapped(const char *text)
{
    ImGui::TextWrapped("%s", text ? text : "");
}

int mw3toolkit_ui_checkbox(const char *label, int *value)
{
    bool checked = value ? (*value != 0) : false;
    if (!ImGui::Checkbox(label ? label : "", &checked)) return 0;
    if (value) *value = checked ? 1 : 0;
    return 1;
}

int mw3toolkit_ui_combo(const char *label, int *current, const char *const *items, int count)
{
    if (!current || !items || count <= 0) return 0;
    return ImGui::Combo(label ? label : "", current, items, count) ? 1 : 0;
}

int mw3toolkit_ui_button(const char *label)
{
    return ImGui::Button(label ? label : "") ? 1 : 0;
}

int mw3toolkit_ui_slider_int(const char *label, int *value, int min_value, int max_value,
                         const char *fmt)
{
    if (!value) return 0;
    return ImGui::SliderInt(label ? label : "", value, min_value, max_value,
                            fmt && fmt[0] ? fmt : "%d") ? 1 : 0;
}

void mw3toolkit_ui_same_line(void)
{
    ImGui::SameLine();
}

void mw3toolkit_ui_tooltip(const char *text)
{
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", text ? text : "");
}

void mw3toolkit_ui_set_next_item_width(float width)
{
    ImGui::SetNextItemWidth(width);
}

void mw3toolkit_ui_begin_child(const char *id, float width, float height)
{
    ImGui::BeginChild(id ? id : "", ImVec2(width, height), true);
}

void mw3toolkit_ui_end_child(void)
{
    ImGui::EndChild();
}

void mw3toolkit_ui_begin_disabled(int disabled)
{
    ImGui::BeginDisabled(disabled != 0);
}

void mw3toolkit_ui_end_disabled(void)
{
    ImGui::EndDisabled();
}

void mw3toolkit_ui_push_id(int id)
{
    ImGui::PushID(id);
}

void mw3toolkit_ui_pop_id(void)
{
    ImGui::PopID();
}

}
