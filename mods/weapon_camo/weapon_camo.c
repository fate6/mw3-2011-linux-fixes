/*
 * Weapon Camo mod for MW3 2011 Toolkit.
 *
 * Client-side viewmodel camo: scans the local weaponDef table and points each
 * camo-capable weapon's gunXModel[0] slot at the selected per-camo model.
 * This never modifies replicated weapon variants or player state, so it does
 * not desync co-op sessions. Each client renders its own selected camo.
 *
 * Config lives in mods/weapon_camo/weapon_camo.ini:
 *   weapon_camo=<0..13>        default camo
 *   camo_<weapon>=<0..13>      per-weapon override (0 = Off)
 */

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "windows.h"
#include "mw3toolkit_host_api.h"

#define CAMO_MAX_WEAPON_BASE 256
#define CAMO_MAX_WEAPONS 128
#define CAMO_RESCAN_TICKS 5
#define CAMO_NAME_LEN 64
#define CAMO_MAX_PREFS 128
#define CAMO_PATH_LEN 1024

typedef char *(*camo_weapon_name_fn)(uint32_t, unsigned char, char *, int);

struct camo_weapon_entry
{
    int base;
    int valid;
    uint64_t wd;
    uintptr_t gx;
    uint64_t orig_gx;
    char name[CAMO_NAME_LEN];
};

struct camo_pref
{
    char name[CAMO_NAME_LEN];
    int camo;
};

static const mw3_host_api_t *g_host;
static char g_config_path[CAMO_PATH_LEN];
static char g_core_config_path[CAMO_PATH_LEN];
static char g_mod_dir[CAMO_PATH_LEN];

static struct camo_weapon_entry g_weapons[CAMO_MAX_WEAPONS];
static int g_weapon_count;
static camo_weapon_name_fn g_name_builder;

static struct camo_pref g_prefs[CAMO_MAX_PREFS];
static int g_pref_count;
static int g_weapon_camo;

static void mod_log(const char *fmt, ...)
{
    char buf[768];
    va_list va;
    int n;
    if (!g_host || !g_host->log) return;
    va_start(va, fmt);
    n = vsnprintf(buf, sizeof(buf), fmt, va);
    va_end(va);
    if (n > 0)
    {
        buf[sizeof(buf) - 1] = 0;
        g_host->log(buf);
    }
}

static char *trim_str(char *s)
{
    char *e;
    while (*s == ' ' || *s == '\t') s++;
    e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) e--;
    *e = 0;
    return s;
}

static int key_is(const char *key, const char *want)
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

static int key_has_prefix_ci(const char *key, const char *prefix)
{
    while (*prefix && *key)
    {
        char a = *key, b = *prefix;
        if (a >= 'A' && a <= 'Z') a += 'a' - 'A';
        if (b >= 'A' && b <= 'Z') b += 'a' - 'A';
        if (a != b) return 0;
        key++; prefix++;
    }
    return *prefix == 0;
}

static int camo_pref_get(const char *name)
{
    int i;
    if (!name || !name[0]) return -1;
    for (i = 0; i < g_pref_count; i++)
        if (strcmp(g_prefs[i].name, name) == 0) return g_prefs[i].camo;
    return -1;
}

static void camo_pref_set(const char *name, int camo)
{
    int i;
    if (!name || !name[0]) return;
    for (i = 0; i < g_pref_count; i++)
    {
        if (strcmp(g_prefs[i].name, name) == 0)
        {
            if (camo < 0)
            {
                for (; i + 1 < g_pref_count; i++) g_prefs[i] = g_prefs[i + 1];
                g_pref_count--;
            }
            else
            {
                if (camo > 13) camo = 13;
                g_prefs[i].camo = camo;
            }
            return;
        }
    }
    if (camo < 0 || g_pref_count >= CAMO_MAX_PREFS) return;
    if (camo > 13) camo = 13;
    snprintf(g_prefs[g_pref_count].name, CAMO_NAME_LEN, "%s", name);
    g_prefs[g_pref_count].camo = camo;
    g_pref_count++;
}

static int camo_range_readable(const void *p, size_t len)
{
    MEMORY_BASIC_INFORMATION mbi;
    uintptr_t a = (uintptr_t)p;
    if (!p || a < 0x10000) return 0;
    if (!VirtualQuery(p, &mbi, sizeof(mbi))) return 0;
    if (mbi.State != MEM_COMMIT) return 0;
    if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return 0;
    return a >= (uintptr_t)mbi.BaseAddress &&
           a + len <= (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
}

static int camo_read_u64(uintptr_t addr, uint64_t *out)
{
    if (!camo_range_readable((const void *)addr, 8)) return 0;
    *out = *(uint64_t *)addr;
    return 1;
}

static int camo_read_asset_name(uint64_t model_ptr, char *out, size_t maxlen)
{
    uint64_t name_ptr = 0;
    size_t i;
    out[0] = 0;
    if (!model_ptr || !camo_read_u64((uintptr_t)model_ptr, &name_ptr) || !name_ptr) return 0;
    if (!camo_range_readable((const void *)(uintptr_t)name_ptr, 4)) return 0;
    for (i = 0; i + 1 < maxlen && i < 120; i++)
    {
        char ch;
        if (!camo_range_readable((const void *)(uintptr_t)(name_ptr + i), 1)) break;
        ch = *(const char *)(uintptr_t)(name_ptr + i);
        if (!ch) break;
        if ((unsigned char)ch < 0x20 || (unsigned char)ch > 0x7e) { out[0] = 0; return 0; }
        out[i] = ch;
    }
    out[i] = 0;
    return out[0] != 0;
}

static void camo_make_weapon_name(int base, char *out, size_t cap)
{
    out[0] = 0;
    if (g_name_builder)
    {
        char buf[128];
        size_t i;
        const char *src;
        buf[0] = 0;
        g_name_builder((uint32_t)base, 0, buf, (int)sizeof(buf));
        buf[sizeof(buf) - 1] = 0;
        for (i = 0, src = buf; *src && i + 1 < cap; src++)
        {
            char c = *src;
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                (c >= '0' && c <= '9') || c == '_')
                out[i++] = c;
        }
        out[i] = 0;
    }
    if (!out[0]) snprintf(out, cap, "base_%d", base);
}

static int camo_weapon_index_by_name(const char *name)
{
    int i;
    for (i = 0; i < g_weapon_count; i++)
        if (strcmp(g_weapons[i].name, name) == 0) return i;
    return -1;
}

static void camo_scan_weapon_table(void)
{
    uintptr_t table;
    int base, seen = 0, prev_count = g_weapon_count;
    int i;

    if (!g_host || !g_host->game_base || !g_host->game_size) return;
    table = (uintptr_t)(g_host->game_base + 0x4e8e60);
    for (i = 0; i < g_weapon_count; i++) g_weapons[i].valid = 0;
    if ((size_t)0x4e8e60 + CAMO_MAX_WEAPON_BASE * 8 <= g_host->game_size &&
        camo_range_readable((const void *)table, CAMO_MAX_WEAPON_BASE * 8))
    {
        for (base = 1; base < CAMO_MAX_WEAPON_BASE; base++)
        {
            uint64_t wd = 0, gx = 0, orig = 0;
            char n0[80], name[CAMO_NAME_LEN];
            int k, has_camo = 0, idx;
            struct camo_weapon_entry *e;

            if (!camo_read_u64(table + (uintptr_t)base * 8, &wd) || !wd) continue;
            if (!camo_range_readable((const void *)(uintptr_t)wd, 0x318)) continue;
            if (!camo_read_u64((uintptr_t)(wd + 8), &gx) || !gx) continue;
            if (!camo_range_readable((const void *)(uintptr_t)gx, 0x80)) continue;
            if (!camo_read_u64((uintptr_t)gx, &orig) || !orig) continue;
            n0[0] = 0;
            if (!camo_read_asset_name(orig, n0, sizeof(n0)) || strncmp(n0, "viewmodel_", 10) != 0) continue;

            for (k = 1; k <= 13; k++)
            {
                uint64_t cand = 0;
                char cn[80];
                if (!camo_read_u64((uintptr_t)(gx + (uintptr_t)k * 8), &cand) || !cand || cand == orig) continue;
                cn[0] = 0;
                if (camo_read_asset_name(cand, cn, sizeof(cn)) && strncmp(cn, "viewmodel_", 10) == 0)
                {
                    has_camo = 1;
                    break;
                }
            }
            if (!has_camo) continue;

            camo_make_weapon_name(base, name, sizeof(name));
            idx = camo_weapon_index_by_name(name);
            if (idx < 0)
            {
                if (g_weapon_count >= CAMO_MAX_WEAPONS) continue;
                idx = g_weapon_count++;
                memset(&g_weapons[idx], 0, sizeof(g_weapons[idx]));
                snprintf(g_weapons[idx].name, sizeof(g_weapons[idx].name), "%s", name);
                g_weapons[idx].base = base;
                g_weapons[idx].wd = wd;
                g_weapons[idx].gx = (uintptr_t)gx;
                g_weapons[idx].orig_gx = orig;
            }
            else
            {
                e = &g_weapons[idx];
                if (e->wd != wd || e->gx != (uintptr_t)gx || e->base != base)
                {
                    e->base = base;
                    e->wd = wd;
                    e->gx = (uintptr_t)gx;
                    e->orig_gx = orig;
                }
            }
            g_weapons[idx].valid = 1;
            seen++;
        }
    }
    if (seen == 0)
    {
        for (i = 0; i < g_weapon_count; i++) g_weapons[i].valid = 0;
        return;
    }
    if (seen != prev_count)
        mod_log("mw3toolkit: weapon_camo: scan found %d camo-capable weapons (total %d)",
                seen, g_weapon_count);
}

static void camo_write_ptr(uintptr_t addr, uint64_t value)
{
    DWORD old_protect;
    if (!camo_range_readable((const void *)addr, 8)) return;
    if (!VirtualProtect((void *)addr, 8, PAGE_EXECUTE_READWRITE, &old_protect)) return;
    *(uint64_t *)addr = value;
    VirtualProtect((void *)addr, 8, old_protect, &old_protect);
}

static void camo_apply_all(void)
{
    int i, global = g_weapon_camo;
    if (global < 0) global = 0;
    if (global > 13) global = 13;

    for (i = 0; i < g_weapon_count; i++)
    {
        struct camo_weapon_entry *w = &g_weapons[i];
        int ov, want;
        uint64_t desired_gx, cur = 0;

        if (!w->valid || !w->gx) continue;
        ov = camo_pref_get(w->name);
        want = ov >= 0 ? ov : global;
        if (want < 0) want = 0;
        if (want > 13) want = 13;

        desired_gx = w->orig_gx;
        if (want > 0)
        {
            uint64_t cand = 0;
            char cn[80];
            cn[0] = 0;
            if (camo_read_u64(w->gx + (uintptr_t)want * 8, &cand) && cand &&
                cand != w->orig_gx &&
                camo_read_asset_name(cand, cn, sizeof(cn)) &&
                strncmp(cn, "viewmodel_", 10) == 0)
                desired_gx = cand;
        }
        if (camo_read_u64(w->gx, &cur) && cur != desired_gx)
        {
            char oldn[80], newn[80];
            oldn[0] = newn[0] = 0;
            camo_read_asset_name(cur, oldn, sizeof(oldn));
            camo_read_asset_name(desired_gx, newn, sizeof(newn));
            camo_write_ptr(w->gx, desired_gx);
            mod_log("mw3toolkit: weapon_camo: %s viewmodel %s -> %s",
                    w->name, oldn[0] ? oldn : "?", newn[0] ? newn : "?");
        }
    }
}

static void parse_config_text(char *data)
{
    char *line = data;
    while (line && *line)
    {
        char *end = strchr(line, '\n');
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
                if (key_is(key, "weapon_camo"))
                    g_weapon_camo = atoi(val);
                else if (key_has_prefix_ci(key, "camo_") && key[5])
                {
                    int cv = atoi(val);
                    if (cv >= 0 && cv <= 13) camo_pref_set(key + 5, cv);
                }
            }
        }
        line = end ? end + 1 : NULL;
    }
}

static void load_config(void)
{
    char data[16384];

    g_weapon_camo = 0;
    g_pref_count = 0;
    if (!g_host || !g_host->read_file) return;
    if (g_config_path[0] && g_host->read_file(g_config_path, data, sizeof(data)) >= 0)
    {
        parse_config_text(data);
        return;
    }
    /* First run with this mod layout: migrate old unified-ini camo keys. */
    if (g_core_config_path[0] && g_host->read_file(g_core_config_path, data, sizeof(data)) >= 0)
        parse_config_text(data);
    if (g_weapon_camo < 0) g_weapon_camo = 0;
    if (g_weapon_camo > 13) g_weapon_camo = 13;
}

static void save_config(void)
{
    char buf[8192];
    int n, i;

    if (g_weapon_camo < 0) g_weapon_camo = 0;
    if (g_weapon_camo > 13) g_weapon_camo = 13;
    n = snprintf(buf, sizeof(buf),
        "# Weapon Camo mod configuration (client-side viewmodel camo)\r\n"
        "# weapon_camo: default camo for weapons without a per-weapon override\r\n"
        "# 0=Off, 1=Classic, 2=Snow, 3=Multicam, 4=Digital Urban, 5=Hex, 6=Choco,\r\n"
        "# 7=Snake, 8=Blue, 9=Red, 10=Autumn, 11=Gold, 12=Marine, 13=Winter.\r\n"
        "# Per-weapon overrides use camo_<weapon>=<0..13>; 0 = Off for that weapon.\r\n"
        "weapon_camo=%d\r\n", g_weapon_camo);
    if (n <= 0 || n >= (int)sizeof(buf)) return;
    for (i = 0; i < g_pref_count; i++)
    {
        int r = snprintf(buf + n, sizeof(buf) - (size_t)n,
                         "camo_%s=%d\r\n", g_prefs[i].name, g_prefs[i].camo);
        if (r <= 0 || r >= (int)(sizeof(buf) - (size_t)n)) break;
        n += r;
    }
    if (!g_host || !g_host->write_file || !g_host->write_file(g_config_path, buf, n))
    {
        mod_log("mw3toolkit: weapon_camo: failed to save %s", g_config_path);
        return;
    }
    mod_log("mw3toolkit: weapon_camo: config saved to %s", g_config_path);
}

static void draw_ui(void)
{
    static const char *camo_names[] = {
        "Off", "Classic", "Snow", "Multicam", "Digital Urban", "Hex",
        "Choco", "Snake", "Blue", "Red", "Autumn", "Gold",
        "Marine", "Winter"
    };
    static const char *override_names[] = {
        "Default", "Off", "Classic", "Snow", "Multicam", "Digital Urban", "Hex",
        "Choco", "Snake", "Blue", "Red", "Autumn", "Gold",
        "Marine", "Winter"
    };
    int value, i;

    if (!g_host) return;
    value = g_weapon_camo;
    if (value < 0) value = 0;
    if (value > 13) value = 13;
    if (g_host->ui_combo("Default weapon camo", &value, camo_names, 14))
        g_weapon_camo = value;
    g_host->ui_tooltip("Default camo for weapons without a per-weapon override.\n"
                       "Client-side viewmodel camo only; each player sees their own choice.\n"
                       "0 = off, 13 = Winter.");

    g_host->ui_separator_text("Per-weapon camo (saved in mods/weapon_camo/weapon_camo.ini)");
    if (g_weapon_count == 0)
    {
        g_host->ui_text_wrapped("No camo-capable weapons loaded yet. Enter Survival or a mission, then reopen this menu.");
        return;
    }
    g_host->ui_begin_child("weapon_camo_list", 0.0f, 190.0f);
    for (i = 0; i < g_weapon_count; i++)
    {
        char raw[64], disp[64], label[96];
        int ov, sel;
        snprintf(raw, sizeof(raw), "%s", g_weapons[i].name);
        if (strncmp(raw, "iw5_", 4) == 0) snprintf(disp, sizeof(disp), "%s", raw + 4);
        else snprintf(disp, sizeof(disp), "%s", raw);
        {
            size_t dl = strlen(disp);
            if (dl > 3 && strcmp(disp + dl - 3, "_mp") == 0) disp[dl - 3] = 0;
        }
        ov = camo_pref_get(raw);
        sel = ov < 0 ? 0 : (ov > 13 ? 14 : ov + 1);
        snprintf(label, sizeof(label), "%s##camo%d", disp, i);
        g_host->ui_set_next_item_width(230.0f);
        g_host->ui_push_id(i);
        if (g_host->ui_combo(label, &sel, override_names, 15))
            camo_pref_set(raw, sel == 0 ? -1 : sel - 1);
        g_host->ui_pop_id();
    }
    g_host->ui_end_child();
    if (g_host->ui_button("Reset per-weapon camos"))
        g_pref_count = 0;
    g_host->ui_tooltip("Removes all per-weapon entries; every weapon follows the default camo.");
}

__declspec(dllexport) int mw3_mod_init(const mw3_host_api_t *api, const char *mod_dir,
                                      const char *config_path, const char *core_config_path)
{
    if (!api || api->api_version != MW3_MOD_API_VERSION ||
        api->struct_size < (uint32_t)sizeof(mw3_host_api_t))
        return 0;
    g_host = api;
    snprintf(g_mod_dir, sizeof(g_mod_dir), "%s", mod_dir ? mod_dir : "");
    snprintf(g_config_path, sizeof(g_config_path), "%s", config_path ? config_path : "");
    snprintf(g_core_config_path, sizeof(g_core_config_path), "%s",
             core_config_path ? core_config_path : "");
    if (api->game_base && api->game_size > 0x21160)
        g_name_builder = (camo_weapon_name_fn)(uintptr_t)(api->game_base + 0x21140);
    load_config();
    camo_scan_weapon_table();
    camo_apply_all();
    mod_log("mw3toolkit: weapon_camo: mod initialized (default=%d, weapons=%d)",
            g_weapon_camo, g_weapon_count);
    return 1;
}

__declspec(dllexport) void mw3_mod_tick(void)
{
    static int scan_counter;
    scan_counter++;
    if (scan_counter >= CAMO_RESCAN_TICKS)
    {
        scan_counter = 0;
        camo_scan_weapon_table();
    }
    camo_apply_all();
}

__declspec(dllexport) void mw3_mod_draw_ui(void)
{
    draw_ui();
}

__declspec(dllexport) void mw3_mod_save_config(void)
{
    save_config();
}

__declspec(dllexport) void mw3_mod_reload_config(void)
{
    load_config();
    mod_log("mw3toolkit: weapon_camo: config reloaded (default=%d, overrides=%d)",
            g_weapon_camo, g_pref_count);
}

__declspec(dllexport) void mw3_mod_reset_defaults(void)
{
    g_weapon_camo = 0;
    g_pref_count = 0;
}
