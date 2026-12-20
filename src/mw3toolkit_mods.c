/*
 * mw3toolkit_mods.c - in-DLL mod loader for external mod DLLs.
 *
 * Layout next to winhttp.dll / the game executable:
 *
 *   mods\<modid>\mod.ini          - manifest (enabled, dll, config, name, version)
 *   mods\<modid>\<modid>.dll      - mod DLL exporting mw3_mod_init (and optional callbacks)
 *   mods\<modid>\<modid>.ini      - per-mod config, owned by the mod
 *
 * Only built when MW3TOOLKIT_MODLOADER is defined; the fixes-only build compiles
 * the no-op stubs at the bottom.
 */

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "windows.h"
#include "mw3toolkit_api.h"
#include "mw3toolkit_host_api.h"
#include "mw3toolkit_ui.h"
#include "mw3toolkit_mods.h"

#ifdef MW3TOOLKIT_MODLOADER

#define MW3_MOD_MAX_MODS 16
#define MW3_MOD_PATH 1024
#define MW3_MOD_BUF 16384

struct mw3_loaded_mod
{
    char id[64];
    char name[96];
    char version[32];
    char dir[MW3_MOD_PATH];
    char config_path[MW3_MOD_PATH];
    HMODULE module;
    mw3_mod_tick_fn tick;
    mw3_mod_draw_ui_fn draw_ui;
    mw3_mod_save_config_fn save_config;
    mw3_mod_reload_config_fn reload_config;
    mw3_mod_reset_defaults_fn reset_defaults;
};

static struct mw3_loaded_mod g_loaded_mods[MW3_MOD_MAX_MODS];
static int g_loaded_mod_count;
static int g_mods_initialized;
static mw3_host_api_t g_host_api;

static char *trim_str(char *s)
{
    char *e;
    while (*s == ' ' || *s == '\t') s++;
    e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) e--;
    *e = 0;
    return s;
}

static int key_is_ci(const char *key, const char *want)
{
    while (*key && *want)
    {
        char a = *key, b = *want;
        if (a >= 'A' && a <= 'Z') a += 'a' - 'A';
        if (b >= 'A' && b <= 'Z') b += 'a' - 'A';
        if (a != b) return 0;
        key++; want++;
    }
    return *key == 0 && *want == 0;
}

static int utf8_to_wide(const char *s, wchar_t *out, int cap)
{
    int n;
    if (!s || !out || cap <= 0) return 0;
    n = MultiByteToWideChar(CP_UTF8, 0, s, -1, out, cap);
    if (n <= 0) out[0] = 0;
    return n > 0;
}

static void wide_to_utf8(const wchar_t *w, char *out, int cap)
{
    int n;
    if (!out || cap <= 0) return;
    out[0] = 0;
    if (!w) return;
    n = WideCharToMultiByte(CP_UTF8, 0, w, -1, out, cap, NULL, NULL);
    if (n <= 0) out[0] = 0;
}

static int host_read_file(const char *path, char *buf, int cap)
{
    wchar_t wpath[MW3_MOD_PATH];
    HANDLE h;
    DWORD got = 0;

    if (!path || !buf || cap <= 1 || !utf8_to_wide(path, wpath, MW3_MOD_PATH)) return -1;
    h = CreateFileW(wpath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                    NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return -1;
    if (!ReadFile(h, buf, (DWORD)(cap - 1), &got, NULL)) got = 0;
    CloseHandle(h);
    buf[got] = 0;
    return (int)got;
}

static int host_write_file(const char *path, const char *data, int len)
{
    wchar_t wpath[MW3_MOD_PATH];
    HANDLE h;
    DWORD written = 0;

    if (!path || !data || len < 0 || !utf8_to_wide(path, wpath, MW3_MOD_PATH)) return 0;
    h = CreateFileW(wpath, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                    NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    if (!WriteFile(h, data, (DWORD)len, &written, NULL) || written != (DWORD)len)
    {
        CloseHandle(h);
        return 0;
    }
    CloseHandle(h);
    return 1;
}

static void log_line(const char *fmt, ...)
{
    char buf[768];
    va_list va;
    int n;
    va_start(va, fmt);
    n = vsnprintf(buf, sizeof(buf), fmt, va);
    va_end(va);
    if (n > 0)
    {
        buf[sizeof(buf) - 1] = 0;
        mw3toolkit_log_str(buf);
    }
}

static void set_str(char *dst, size_t cap, const char *src)
{
    if (!dst || cap == 0) return;
    snprintf(dst, cap, "%s", src ? src : "");
}

static void parse_manifest(const char *text, const char *mod_id,
                           int *enabled, char *dll, size_t dll_cap,
                           char *config, size_t config_cap,
                           char *name, size_t name_cap,
                           char *version, size_t version_cap)
{
    char data[MW3_MOD_BUF];
    char *line, *end;

    *enabled = 1;
    snprintf(dll, dll_cap, "%s.dll", mod_id);
    snprintf(config, config_cap, "%s.ini", mod_id);
    set_str(name, name_cap, mod_id);
    set_str(version, version_cap, "?");

    if (!text) return;
    snprintf(data, sizeof(data), "%s", text);
    line = data;
    while (line && *line)
    {
        end = strchr(line, '\n');
        if (end) *end = 0;
        line = trim_str(line);
        if (*line && *line != '#' && *line != ';' && *line != '[')
        {
            char *eq = strchr(line, '=');
            if (eq)
            {
                char *key, *val;
                *eq = 0;
                key = trim_str(line);
                val = trim_str(eq + 1);
                if (key_is_ci(key, "enabled")) *enabled = atoi(val) ? 1 : 0;
                else if (key_is_ci(key, "dll")) set_str(dll, dll_cap, val);
                else if (key_is_ci(key, "config")) set_str(config, config_cap, val);
                else if (key_is_ci(key, "name")) set_str(name, name_cap, val);
                else if (key_is_ci(key, "version")) set_str(version, version_cap, val);
            }
        }
        line = end ? end + 1 : NULL;
    }
}

static void init_host_api(uint64_t game_base, uint64_t game_size)
{
    memset(&g_host_api, 0, sizeof(g_host_api));
    g_host_api.api_version = MW3_MOD_API_VERSION;
    g_host_api.struct_size = (uint32_t)sizeof(g_host_api);
    g_host_api.game_base = game_base;
    g_host_api.game_size = game_size;
    g_host_api.log = mw3toolkit_log_str;
    g_host_api.read_file = host_read_file;
    g_host_api.write_file = host_write_file;
    g_host_api.ui_separator_text = mw3toolkit_ui_separator_text;
    g_host_api.ui_text = mw3toolkit_ui_text;
    g_host_api.ui_text_disabled = mw3toolkit_ui_text_disabled;
    g_host_api.ui_text_wrapped = mw3toolkit_ui_text_wrapped;
    g_host_api.ui_checkbox = mw3toolkit_ui_checkbox;
    g_host_api.ui_combo = mw3toolkit_ui_combo;
    g_host_api.ui_button = mw3toolkit_ui_button;
    g_host_api.ui_slider_int = mw3toolkit_ui_slider_int;
    g_host_api.ui_same_line = mw3toolkit_ui_same_line;
    g_host_api.ui_tooltip = mw3toolkit_ui_tooltip;
    g_host_api.ui_set_next_item_width = mw3toolkit_ui_set_next_item_width;
    g_host_api.ui_begin_child = mw3toolkit_ui_begin_child;
    g_host_api.ui_end_child = mw3toolkit_ui_end_child;
    g_host_api.ui_begin_disabled = mw3toolkit_ui_begin_disabled;
    g_host_api.ui_end_disabled = mw3toolkit_ui_end_disabled;
    g_host_api.ui_push_id = mw3toolkit_ui_push_id;
    g_host_api.ui_pop_id = mw3toolkit_ui_pop_id;
}

void mw3toolkit_mods_init(uint64_t game_base, uint64_t game_size)
{
    HMODULE host_module = NULL;
    wchar_t host_path[MW3_MOD_PATH];
    wchar_t mods_path[MW3_MOD_PATH];
    wchar_t pattern[MW3_MOD_PATH];
    wchar_t dir_names[MW3_MOD_MAX_MODS][160];
    int dir_count = 0, i, j;
    char game_dir_utf8[MW3_MOD_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE find;

    if (g_mods_initialized) return;
    g_mods_initialized = 1;
    if (!game_base || !game_size) return;
    init_host_api(game_base, game_size);

    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCWSTR)(void *)&mw3toolkit_mods_init, &host_module))
        host_module = GetModuleHandleW(L"winhttp.dll");
    if (!host_module || !GetModuleFileNameW(host_module, host_path, MW3_MOD_PATH))
    {
        log_line("mw3toolkit: mods: WARNING cannot resolve winhttp.dll path");
        return;
    }
    {
        wchar_t *slash = wcsrchr(host_path, L'\\');
        wchar_t *slash2 = wcsrchr(host_path, L'/');
        if (slash2 && (!slash || slash2 > slash)) slash = slash2;
        if (slash) *slash = 0;
    }
    wide_to_utf8(host_path, game_dir_utf8, MW3_MOD_PATH);
    swprintf(mods_path, MW3_MOD_PATH, L"%ls\\mods", host_path);
    if (GetFileAttributesW(mods_path) == INVALID_FILE_ATTRIBUTES ||
        !(GetFileAttributesW(mods_path) & FILE_ATTRIBUTE_DIRECTORY))
    {
        log_line("mw3toolkit: mods: loader active, no mods directory at %ls", mods_path);
        return;
    }

    swprintf(pattern, MW3_MOD_PATH, L"%ls\\*", mods_path);
    find = FindFirstFileW(pattern, &fd);
    if (find != INVALID_HANDLE_VALUE)
    {
        do
        {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            if (dir_count >= MW3_MOD_MAX_MODS) break;
            lstrcpynW(dir_names[dir_count], fd.cFileName, 160);
            dir_count++;
        } while (FindNextFileW(find, &fd));
        FindClose(find);
    }
    /* Deterministic load order by mod directory name. */
    for (i = 1; i < dir_count; i++)
    {
        wchar_t key[160];
        lstrcpynW(key, dir_names[i], 160);
        j = i - 1;
        while (j >= 0 && _wcsicmp(dir_names[j], key) > 0)
        {
            memcpy(dir_names[j + 1], dir_names[j], 160 * sizeof(wchar_t));
            j--;
        }
        memcpy(dir_names[j + 1], key, 160 * sizeof(wchar_t));
    }

    for (i = 0; i < dir_count && g_loaded_mod_count < MW3_MOD_MAX_MODS; i++)
    {
        char mod_id[160];
        char mod_dir_utf8[MW3_MOD_PATH];
        char manifest_path[MW3_MOD_PATH];
        char manifest_text[MW3_MOD_BUF];
        char dll_name[128], config_name[128], mod_name[96], mod_version[32];
        char dll_path[MW3_MOD_PATH], config_path[MW3_MOD_PATH];
        char core_config_path[MW3_MOD_PATH];
        wchar_t dll_path_w[MW3_MOD_PATH];
        int enabled = 1;
        HMODULE module;
        mw3_mod_init_fn init_fn;
        mw3_mod_tick_fn tick_fn;
        mw3_mod_draw_ui_fn draw_ui_fn;
        mw3_mod_save_config_fn save_fn;
        mw3_mod_reload_config_fn reload_fn;
        mw3_mod_reset_defaults_fn reset_fn;
        unsigned long err;

        wide_to_utf8(dir_names[i], mod_id, sizeof(mod_id));
        snprintf(mod_dir_utf8, sizeof(mod_dir_utf8), "%s\\mods\\%s", game_dir_utf8, mod_id);
        snprintf(manifest_path, sizeof(manifest_path), "%s\\mod.ini", mod_dir_utf8);
        if (host_read_file(manifest_path, manifest_text, sizeof(manifest_text)) < 0)
        {
            log_line("mw3toolkit: mods: skipping %s (no mod.ini)", mod_id);
            continue;
        }
        parse_manifest(manifest_text, mod_id, &enabled,
                       dll_name, sizeof(dll_name), config_name, sizeof(config_name),
                       mod_name, sizeof(mod_name), mod_version, sizeof(mod_version));
        if (!enabled)
        {
            log_line("mw3toolkit: mods: %s disabled in mod.ini", mod_id);
            continue;
        }
        snprintf(dll_path, sizeof(dll_path), "%s\\%s", mod_dir_utf8, dll_name);
        if (!utf8_to_wide(dll_path, dll_path_w, MW3_MOD_PATH))
        {
            log_line("mw3toolkit: mods: bad dll path for %s", mod_id);
            continue;
        }
        module = LoadLibraryW(dll_path_w);
        if (!module)
        {
            err = (unsigned long)GetLastError();
            log_line("mw3toolkit: mods: failed to load %s (err=%lu)", dll_path, err);
            continue;
        }
        init_fn = (mw3_mod_init_fn)(void *)GetProcAddress(module, "mw3_mod_init");
        if (!init_fn)
        {
            log_line("mw3toolkit: mods: %s missing mw3_mod_init export", dll_name);
            FreeLibrary(module);
            continue;
        }
        tick_fn = (mw3_mod_tick_fn)(void *)GetProcAddress(module, "mw3_mod_tick");
        draw_ui_fn = (mw3_mod_draw_ui_fn)(void *)GetProcAddress(module, "mw3_mod_draw_ui");
        save_fn = (mw3_mod_save_config_fn)(void *)GetProcAddress(module, "mw3_mod_save_config");
        reload_fn = (mw3_mod_reload_config_fn)(void *)GetProcAddress(module, "mw3_mod_reload_config");
        reset_fn = (mw3_mod_reset_defaults_fn)(void *)GetProcAddress(module, "mw3_mod_reset_defaults");
        snprintf(config_path, sizeof(config_path), "%s\\%s", mod_dir_utf8, config_name);
        snprintf(core_config_path, sizeof(core_config_path), "%s\\mw3toolkit.ini", game_dir_utf8);
        if (!init_fn(&g_host_api, mod_dir_utf8, config_path, core_config_path))
        {
            log_line("mw3toolkit: mods: %s failed to initialize", mod_id);
            FreeLibrary(module);
            continue;
        }
        {
            struct mw3_loaded_mod *m = &g_loaded_mods[g_loaded_mod_count++];
            memset(m, 0, sizeof(*m));
            set_str(m->id, sizeof(m->id), mod_id);
            set_str(m->name, sizeof(m->name), mod_name);
            set_str(m->version, sizeof(m->version), mod_version);
            set_str(m->dir, sizeof(m->dir), mod_dir_utf8);
            set_str(m->config_path, sizeof(m->config_path), config_path);
            m->module = module;
            m->tick = tick_fn;
            m->draw_ui = draw_ui_fn;
            m->save_config = save_fn;
            m->reload_config = reload_fn;
            m->reset_defaults = reset_fn;
            log_line("mw3toolkit: mods: loaded '%s' (%s %s)", m->id, m->name, m->version);
        }
    }
    log_line("mw3toolkit: mods: loader active (%d mod%s)", g_loaded_mod_count,
             g_loaded_mod_count == 1 ? "" : "s");
}

void mw3toolkit_mods_tick(void)
{
    int i;
    for (i = 0; i < g_loaded_mod_count; i++)
    {
        if (g_loaded_mods[i].tick) g_loaded_mods[i].tick();
    }
}

void mw3toolkit_mods_draw_ui(void)
{
    int i;
    if (g_loaded_mod_count == 0) return;
    mw3toolkit_ui_separator_text("Mods");
    for (i = 0; i < g_loaded_mod_count; i++)
    {
        struct mw3_loaded_mod *m = &g_loaded_mods[i];
        char heading[192];
        snprintf(heading, sizeof(heading), "%s  [%s %s]", m->name, m->id, m->version);
        mw3toolkit_ui_separator_text(heading);
        if (m->draw_ui) m->draw_ui();
    }
}

void mw3toolkit_mods_save_configs(void)
{
    int i;
    for (i = 0; i < g_loaded_mod_count; i++)
        if (g_loaded_mods[i].save_config) g_loaded_mods[i].save_config();
}

void mw3toolkit_mods_reload_configs(void)
{
    int i;
    for (i = 0; i < g_loaded_mod_count; i++)
        if (g_loaded_mods[i].reload_config) g_loaded_mods[i].reload_config();
}

void mw3toolkit_mods_reset_defaults(void)
{
    int i;
    for (i = 0; i < g_loaded_mod_count; i++)
        if (g_loaded_mods[i].reset_defaults) g_loaded_mods[i].reset_defaults();
}

#else

void mw3toolkit_mods_init(uint64_t game_base, uint64_t game_size)
{
    (void)game_base; (void)game_size;
}

void mw3toolkit_mods_tick(void) {}
void mw3toolkit_mods_draw_ui(void) {}
void mw3toolkit_mods_save_configs(void) {}
void mw3toolkit_mods_reload_configs(void) {}
void mw3toolkit_mods_reset_defaults(void) {}

#endif
