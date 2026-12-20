/*
 * Weapon Camo mod for MW3 2011 Toolkit.
 *
 * Client-side viewmodel camo: scans the local weaponDef table and points each
 * camo-capable weapon's gunXModel[0] slot at the selected per-camo model.
 * This never modifies replicated weapon variants or player state, so it does
 * not desync co-op sessions. Each client renders its own selected camo.
 *
 * Stock camos 1..13 come from the game's existing viewmodel_*_<camo> models.
 * Additional custom camos can be supplied by data mods (mod.ini type=data):
 * their camo.ini defines id/name/base_camo/color_texture/spec_texture and
 * optional keep_spec/keep_detail flags. The mod patches the base camo's
 * material texture slots with D3D9 textures created from the data mod's DDS
 * files (color map, optional specular map, and a neutral mid-gray detail map
 * unless keep_detail=1).
 *
 * Config lives in mods/weapon_camo/weapon_camo.ini:
 *   weapon_camo=<camo id>       default camo (0 off, 1..13 stock, 14+ custom)
 *   camo_<weapon>=<camo id>     per-weapon override (0 = Off)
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
#define CAMO_STOCK_MAX 13
#define CAMO_CUSTOM_MAX 8
#define CAMO_ID_LIMIT 32
#define CAMO_DDS_MAX (8 * 1024 * 1024)
#define CAMO_MAX_PATCH_SLOTS 32

typedef char *(*camo_weapon_name_fn)(uint32_t, unsigned char, char *, int);

struct custom_camo_entry
{
    int id;
    char name[48];
    int base_camo;
    int keep_spec;
    int keep_detail;
    char color_path[CAMO_PATH_LEN];
    char spec_path[CAMO_PATH_LEN];
    uint64_t color_tex;
    uint64_t spec_tex;
    int color_w, color_h, spec_w, spec_h;
    int tex_warned;
};

struct camo_patch_slot
{
    uintptr_t entry_addr;
    uint64_t orig_img;
};


#define CAMO_ORIG_SLOTS 512
struct camo_orig_slot
{
    uintptr_t addr;
    uint64_t orig;
};
static struct camo_orig_slot g_orig_slots[CAMO_ORIG_SLOTS];
static int g_orig_slot_count;

static uint64_t camo_orig_get_or_add(uintptr_t addr, uint64_t current)
{
    int i;
    for (i = 0; i < g_orig_slot_count; i++)
        if (g_orig_slots[i].addr == addr) return g_orig_slots[i].orig;
    if (g_orig_slot_count < CAMO_ORIG_SLOTS)
    {
        g_orig_slots[g_orig_slot_count].addr = addr;
        g_orig_slots[g_orig_slot_count].orig = current;
        g_orig_slot_count++;
    }
    return current;
}

struct camo_weapon_entry
{
    int base;
    int valid;
    uint64_t wd;
    uintptr_t gx;
    uint64_t orig_gx;
    char name[CAMO_NAME_LEN];
    int patch_camo_id;
    uintptr_t patch_model;
    struct camo_patch_slot patches[CAMO_MAX_PATCH_SLOTS];
    int patch_count;
};

struct camo_pref
{
    char name[CAMO_NAME_LEN];
    int camo;
};

static const char *g_stock_names[14] = {
    "Off", "Classic", "Snow", "Multicam", "Digital Urban", "Hex",
    "Choco", "Snake", "Blue", "Red", "Autumn", "Gold",
    "Marine", "Winter"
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
static struct custom_camo_entry g_customs[CAMO_CUSTOM_MAX];
static int g_custom_count;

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

static struct custom_camo_entry *camo_find_custom(int id)
{
    int i;
    for (i = 0; i < g_custom_count; i++)
        if (g_customs[i].id == id) return &g_customs[i];
    return NULL;
}

static int camo_valid_id(int id)
{
    if (id >= 0 && id <= CAMO_STOCK_MAX) return 1;
    return camo_find_custom(id) != NULL;
}

static int camo_max_id(void)
{
    int id = CAMO_STOCK_MAX, i;
    for (i = 0; i < g_custom_count; i++)
        if (g_customs[i].id > id) id = g_customs[i].id;
    if (id >= CAMO_ID_LIMIT) id = CAMO_ID_LIMIT - 1;
    return id;
}

static const char *camo_name_for_id(int id)
{
    struct custom_camo_entry *cc;
    if (id >= 0 && id <= CAMO_STOCK_MAX) return g_stock_names[id];
    cc = camo_find_custom(id);
    if (cc && cc->name[0]) return cc->name;
    return "Custom";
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
                g_prefs[i].camo = camo;
            }
            return;
        }
    }
    if (camo < 0 || g_pref_count >= CAMO_MAX_PREFS) return;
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

static int camo_read_bytes(uintptr_t addr, void *out, size_t len)
{
    if (!out || !camo_range_readable((const void *)addr, len)) return 0;
    memcpy(out, (const void *)addr, len);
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

static int camo_join_path(char *out, size_t cap, const char *dir, const char *rel)
{
    size_t n;
    if (!out || cap == 0 || !dir || !rel || !rel[0]) return 0;
    n = strlen(dir);
    if (n >= cap) return 0;
    memcpy(out, dir, n);
    if (n > 0 && out[n - 1] != '\\' && out[n - 1] != '/')
    {
        if (n + 1 >= cap) return 0;
        out[n++] = '\\';
    }
    while (*rel && n + 1 < cap)
    {
        char c = *rel++;
        out[n++] = (c == '/') ? '\\' : c;
    }
    out[n] = 0;
    return 1;
}

static void *camo_alloc(size_t size)
{
    if (size < 0x20) size = 0x20;
    return VirtualAlloc(NULL, (size + 0xFFF) & ~((size_t)0xFFF),
                        MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
}

static unsigned int camo_rd32(const unsigned char *p)
{
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8) |
           ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
}

static int camo_load_dds_texture(const char *path, int *out_w, int *out_h,
                                 uint64_t *out_tex, int log_fail)
{
    unsigned char *buf = NULL;
    unsigned char *swapped = NULL;
    int n, w, h, bgra;
    unsigned int fourcc, bits, rmask, gmask, bmask, amask;
    size_t imgbytes;
    const unsigned char *pixels;
    void *tex;

    buf = (unsigned char *)malloc(CAMO_DDS_MAX);
    if (!buf) return 0;
    n = g_host && g_host->read_file ? g_host->read_file(path, (char *)buf, CAMO_DDS_MAX) : -1;
    if (n < 128 || memcmp(buf, "DDS ", 4) != 0)
    {
        if (log_fail) mod_log("mw3toolkit: weapon_camo: failed to read DDS %s", path);
        free(buf);
        return 0;
    }
    h = (int)camo_rd32(buf + 12);
    w = (int)camo_rd32(buf + 16);
    fourcc = camo_rd32(buf + 84);
    bits = camo_rd32(buf + 88);
    rmask = camo_rd32(buf + 92);
    gmask = camo_rd32(buf + 96);
    bmask = camo_rd32(buf + 100);
    amask = camo_rd32(buf + 104);
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096 || bits != 32 || fourcc != 0)
    {
        if (log_fail) mod_log("mw3toolkit: weapon_camo: unsupported DDS format in %s (%dx%d fourcc=%08x bits=%u)",
                              path, w, h, fourcc, bits);
        free(buf);
        return 0;
    }
    imgbytes = (size_t)w * (size_t)h * 4;
    if ((size_t)n < 128 + imgbytes)
    {
        if (log_fail) mod_log("mw3toolkit: weapon_camo: DDS too short %s (%d < %u)",
                              path, n, (unsigned int)(128 + imgbytes));
        free(buf);
        return 0;
    }
    (void)amask;
    bgra = (rmask == 0x00FF0000u && gmask == 0x0000FF00u && bmask == 0x000000FFu);
    if (!bgra)
    {
        if (!(rmask == 0x000000FFu && gmask == 0x0000FF00u && bmask == 0x00FF0000u))
        {
            if (log_fail) mod_log("mw3toolkit: weapon_camo: unsupported DDS masks in %s (%08x/%08x/%08x)",
                                  path, rmask, gmask, bmask);
            free(buf);
            return 0;
        }
        swapped = (unsigned char *)malloc(imgbytes);
        if (!swapped) { free(buf); return 0; }
        {
            size_t i;
            for (i = 0; i < imgbytes; i += 4)
            {
                swapped[i + 0] = buf[128 + i + 2];
                swapped[i + 1] = buf[128 + i + 1];
                swapped[i + 2] = buf[128 + i + 0];
                swapped[i + 3] = buf[128 + i + 3];
            }
        }
        pixels = swapped;
    }
    else
    {
        pixels = buf + 128;
    }
    tex = (g_host && g_host->create_texture_bgra)
              ? g_host->create_texture_bgra(pixels, w, h, 1)
              : NULL;
    free(swapped);
    free(buf);
    if (!tex)
    {
        if (log_fail) mod_log("mw3toolkit: weapon_camo: could not create D3D9 texture for %s", path);
        return 0;
    }
    *out_w = w;
    *out_h = h;
    *out_tex = (uint64_t)(uintptr_t)tex;
    return 1;
}

static int custom_camo_ensure_textures(struct custom_camo_entry *cc)
{
    int log_fail;
    if (!cc) return 0;
    if (cc->color_tex && (cc->keep_spec || cc->spec_tex)) return 1;
    if (!g_host || !g_host->create_texture_bgra) return 0;
    log_fail = !cc->tex_warned;
    if (!cc->color_tex && cc->color_path[0])
        camo_load_dds_texture(cc->color_path, &cc->color_w, &cc->color_h, &cc->color_tex, log_fail);
    if (!cc->keep_spec && !cc->spec_tex && cc->spec_path[0])
        camo_load_dds_texture(cc->spec_path, &cc->spec_w, &cc->spec_h, &cc->spec_tex, log_fail);
    if (cc->color_tex && (cc->keep_spec || cc->spec_tex))
        return 1;
    cc->tex_warned = 1;
    return 0;
}

static void custom_camo_load_defs(void)
{
    int n, i;

    memset(g_customs, 0, sizeof(g_customs));
    g_custom_count = 0;
    g_weapon_camo = 0; /* will be reloaded from config after definitions */
    if (!g_host || !g_host->data_mod_count || !g_host->data_mod_get) return;
    n = g_host->data_mod_count();
    for (i = 0; i < n && g_custom_count < CAMO_CUSTOM_MAX; i++)
    {
        char idbuf[96], namebuf[96], dir[CAMO_PATH_LEN], cfg[CAMO_PATH_LEN];
        char data[4096];
        char *line;
        int cid = -1, base_camo = 11, keep_spec = 0, keep_detail = 0;
        char cname[48] = "", color_rel[512] = "", spec_rel[512] = "";

        if (!g_host->data_mod_get(i, idbuf, sizeof(idbuf), namebuf, sizeof(namebuf),
                                  dir, sizeof(dir), cfg, sizeof(cfg)))
            continue;
        if (g_host->read_file(cfg, data, sizeof(data)) < 0)
        {
            mod_log("mw3toolkit: weapon_camo: data mod '%s' has no readable config %s", idbuf, cfg);
            continue;
        }
        line = data;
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
                    if (key_is(key, "id")) cid = atoi(val);
                    else if (key_is(key, "name")) snprintf(cname, sizeof(cname), "%s", val);
                    else if (key_is(key, "base_camo")) base_camo = atoi(val);
                    else if (key_is(key, "keep_spec")) keep_spec = atoi(val) != 0;
                    else if (key_is(key, "keep_detail")) keep_detail = atoi(val) != 0;
                    else if (key_is(key, "color_texture")) snprintf(color_rel, sizeof(color_rel), "%s", val);
                    else if (key_is(key, "spec_texture")) snprintf(spec_rel, sizeof(spec_rel), "%s", val);
                }
            }
            line = end ? end + 1 : NULL;
        }
        if (cid < 14 || cid >= CAMO_ID_LIMIT)
        {
            mod_log("mw3toolkit: weapon_camo: data mod '%s' skipped (camo id %d must be 14..%d)",
                    idbuf, cid, CAMO_ID_LIMIT - 1);
            continue;
        }
        if (camo_find_custom(cid))
        {
            mod_log("mw3toolkit: weapon_camo: data mod '%s' skipped (duplicate camo id %d)", idbuf, cid);
            continue;
        }
        if (!color_rel[0] || (!spec_rel[0] && !keep_spec))
        {
            mod_log("mw3toolkit: weapon_camo: data mod '%s' skipped (missing color_texture/spec_texture)", idbuf);
            continue;
        }
        if (base_camo < 0 || base_camo > CAMO_STOCK_MAX) base_camo = 11;
        {
            struct custom_camo_entry *cc = &g_customs[g_custom_count];
            memset(cc, 0, sizeof(*cc));
            cc->id = cid;
            snprintf(cc->name, sizeof(cc->name), "%s", cname[0] ? cname : namebuf[0] ? namebuf : "Custom");
            cc->base_camo = base_camo;
            cc->keep_spec = keep_spec;
            cc->keep_detail = keep_detail;
            if (!camo_join_path(cc->color_path, sizeof(cc->color_path), dir, color_rel) ||
                (!keep_spec && !camo_join_path(cc->spec_path, sizeof(cc->spec_path), dir, spec_rel)))
            {
                mod_log("mw3toolkit: weapon_camo: data mod '%s' skipped (texture path too long)", idbuf);
                continue;
            }
            mod_log("mw3toolkit: weapon_camo: data camo '%s' id=%d base_camo=%d keep_spec=%d keep_detail=%d (+%s)",
                    cc->name, cc->id, cc->base_camo, cc->keep_spec, cc->keep_detail, idbuf);
            g_custom_count++;
        }
    }
}

static void camo_restore_patches(struct camo_weapon_entry *w);

static void camo_scan_weapon_table(void)
{
    uintptr_t table;
    static int last_seen = -1;
    int base, seen = 0, added = 0;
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

            for (k = 1; k <= CAMO_STOCK_MAX; k++)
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
                added++;
            }
            else
            {
                e = &g_weapons[idx];
                if (e->wd != wd || e->gx != (uintptr_t)gx || e->base != base)
                {
                    camo_restore_patches(e);
                    e->base = base;
                    e->wd = wd;
                    e->gx = (uintptr_t)gx;
                    e->orig_gx = orig;
                    e->patch_camo_id = 0;
                    e->patch_model = 0;
                    e->patch_count = 0;
                }
            }
            g_weapons[idx].valid = 1;
            seen++;
        }
    }
    if (seen == 0)
    {
        for (i = 0; i < g_weapon_count; i++)
        {
            camo_restore_patches(&g_weapons[i]);
            g_weapons[i].valid = 0;
        }
        last_seen = 0;
        return;
    }
    if (added > 0 || seen != last_seen)
        mod_log("mw3toolkit: weapon_camo: scan found %d camo-capable weapons (%d tracked)",
                seen, g_weapon_count);
    last_seen = seen;
}

static void camo_write_ptr(uintptr_t addr, uint64_t value)
{
    DWORD old_protect;
    if (!camo_range_readable((const void *)addr, 8)) return;
    if (!VirtualProtect((void *)addr, 8, PAGE_EXECUTE_READWRITE, &old_protect)) return;
    *(uint64_t *)addr = value;
    VirtualProtect((void *)addr, 8, old_protect, &old_protect);
}

static uint64_t camo_clone_image(uint64_t orig, uint64_t tex, int width, int height)
{
    unsigned char ibuf[0x28];
    void *img;
    if (!orig || !tex) return orig;
    if (!camo_read_bytes((uintptr_t)orig, ibuf, sizeof(ibuf))) return orig;
    img = camo_alloc(0x40);
    if (!img) return orig;
    memset(img, 0, 0x40);
    memcpy(img, ibuf, sizeof(ibuf));
    memcpy(img, &tex, sizeof(tex));
    if (width > 0 && width <= 65535) memcpy((unsigned char *)img + 24, &width, 2);
    if (height > 0 && height <= 65535) memcpy((unsigned char *)img + 26, &height, 2);
    return (uint64_t)(uintptr_t)img;
}

static void camo_restore_patches(struct camo_weapon_entry *w)
{
    int i;
    if (!w) return;
    if (w->patch_count > 0)
    {
        for (i = 0; i < w->patch_count; i++)
        {
            uint64_t before = 0, after = 0;
            uintptr_t addr = w->patches[i].entry_addr;
            uint64_t orig = w->patches[i].orig_img;
            camo_read_u64(addr, &before);
            camo_write_ptr(addr, orig);
            camo_read_u64(addr, &after);
            if (before != 0 && after != orig)
                mod_log("mw3toolkit: weapon_camo: WARNING restore failed for %s at %p: %p -> %p (want %p)",
                        w->name, (void *)addr, (void *)(uintptr_t)before,
                        (void *)(uintptr_t)after, (void *)(uintptr_t)orig);
        }
        mod_log("mw3toolkit: weapon_camo: %s restored base camo material (%d slots)",
                w->name, w->patch_count);
    }
    w->patch_count = 0;
    w->patch_camo_id = 0;
    w->patch_model = 0;
}

static uint64_t camo_neutral_detail_tex(void)
{
    static uint64_t gray_tex = 0;
    unsigned char px[4 * 4 * 4];
    if (!gray_tex && g_host && g_host->create_texture_bgra)
    {
        memset(px, 128, sizeof(px));
        {
            int i;
            for (i = 3; i < (int)sizeof(px); i += 4) px[i] = 255;
        }
        gray_tex = (uint64_t)(uintptr_t)g_host->create_texture_bgra(px, 4, 4, 1);
    }
    return gray_tex;
}

static int camo_apply_custom_material(struct camo_weapon_entry *w, uint64_t base_model,
                                      const struct custom_camo_entry *cc)
{
    unsigned char xbuf[0x1b0];
    uint64_t mh = 0;
    uint64_t seen_mat[8];
    int seen_count = 0;
    int i, j;
    uint8_t nsurf;

    if (!w || !cc || !base_model || !cc->color_tex) return 0;
    if (w->patch_model == (uintptr_t)base_model && w->patch_camo_id == cc->id &&
        w->patch_count > 0)
        return 1;

    camo_restore_patches(w);
    if (!camo_read_bytes((uintptr_t)base_model, xbuf, sizeof(xbuf))) return 0;
    memcpy(&mh, xbuf + 88, 8);
    nsurf = xbuf[10];
    if (nsurf < 1) nsurf = 1;
    if (nsurf > 8) nsurf = 8;

    for (i = 0; i < nsurf && mh; i++)
    {
        uint64_t mat = 0, tt = 0;
        uint8_t tc = 0;
        int dup = 0, k;
        if (!camo_read_u64((uintptr_t)mh + (uintptr_t)i * 8, &mat) || !mat) continue;
        for (k = 0; k < seen_count; k++)
            if (seen_mat[k] == mat) dup = 1;
        if (dup) continue;
        if (seen_count < 8) seen_mat[seen_count++] = mat;
        if (!camo_read_bytes((uintptr_t)mat + 86, &tc, 1)) continue;
        if (!camo_read_bytes((uintptr_t)mat + 104, &tt, 8) || !tt) continue;
        if (tc == 0 || tc > 16) continue;
        for (j = 0; j < (int)tc; j++)
        {
            uintptr_t entry = (uintptr_t)tt + (uintptr_t)j * 16;
            uint8_t sem = 0;
            uint64_t img = 0, new_img = 0;
            if (!camo_read_bytes(entry + 7, &sem, 1)) continue;
            if (sem != 2 && sem != 3 && sem != 8) continue;
            if (!camo_read_u64(entry + 8, &img) || !img) continue;
            if (w->patch_count >= CAMO_MAX_PATCH_SLOTS)
            {
                mod_log("mw3toolkit: weapon_camo: WARNING patch slot limit reached for %s", w->name);
                break;
            }
            uint64_t orig_img = camo_orig_get_or_add(entry + 8, img);
            uint64_t clone_src = orig_img ? orig_img : img;
            if (sem == 2)
                new_img = camo_clone_image(clone_src, cc->color_tex, cc->color_w, cc->color_h);
            else if (sem == 8)
            {
                if (cc->keep_spec) continue;
                new_img = camo_clone_image(clone_src, cc->spec_tex, cc->spec_w, cc->spec_h);
            }
            else
            {
                uint64_t wt;
                if (cc->keep_detail) continue;
                wt = camo_neutral_detail_tex();
                if (wt) new_img = camo_clone_image(clone_src, wt, 4, 4);
            }
            if (!new_img || new_img == clone_src) continue;
            w->patches[w->patch_count].entry_addr = entry + 8;
            w->patches[w->patch_count].orig_img = orig_img;
            w->patch_count++;
            camo_write_ptr(entry + 8, new_img);
        }
    }
    if (w->patch_count == 0)
        return 0;
    w->patch_camo_id = cc->id;
    w->patch_model = (uintptr_t)base_model;
    mod_log("mw3toolkit: weapon_camo: patched %s base camo material for %s (id=%d, %d textures)",
            w->name, cc->name, cc->id, w->patch_count);
    return 1;
}

static void camo_apply_all(void)
{
    int i, global = g_weapon_camo;
    if (!camo_valid_id(global)) global = 0;

    for (i = 0; i < g_weapon_count; i++)
    {
        struct camo_weapon_entry *w = &g_weapons[i];
        int ov, want;
        uint64_t desired_gx, cur = 0;
        struct custom_camo_entry *cc = NULL;

        if (!w->valid || !w->gx) continue;
        ov = camo_pref_get(w->name);
        want = (ov >= 0 && camo_valid_id(ov)) ? ov : global;
        if (!camo_valid_id(want)) want = 0;

        desired_gx = w->orig_gx;
        if (want > CAMO_STOCK_MAX)
        {
            int custom_ok = 0;
            cc = camo_find_custom(want);
            if (cc && custom_camo_ensure_textures(cc))
            {
                uint64_t base_model = 0;
                if (camo_read_u64(w->gx + (uintptr_t)cc->base_camo * 8, &base_model) && base_model)
                {
                    if (camo_apply_custom_material(w, base_model, cc))
                    {
                        desired_gx = base_model;
                        custom_ok = 1;
                    }
                }
            }
            if (!custom_ok) camo_restore_patches(w);
        }
        else
        {
            camo_restore_patches(w);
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
        }
        if (camo_read_u64(w->gx, &cur) && cur != desired_gx)
        {
            char oldn[80], newn[80];
            oldn[0] = newn[0] = 0;
            camo_read_asset_name(cur, oldn, sizeof(oldn));
            camo_read_asset_name(desired_gx, newn, sizeof(newn));
            camo_write_ptr(w->gx, desired_gx);
            mod_log("mw3toolkit: weapon_camo: %s viewmodel %s -> %s%s",
                    w->name, oldn[0] ? oldn : "?", newn[0] ? newn : "?",
                    cc ? " (data mod)" : "");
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
                {
                    int cv = atoi(val);
                    if (camo_valid_id(cv)) g_weapon_camo = cv;
                }
                else if (key_has_prefix_ci(key, "camo_") && key[5])
                {
                    int cv = atoi(val);
                    if (camo_valid_id(cv)) camo_pref_set(key + 5, cv);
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
    if (!camo_valid_id(g_weapon_camo)) g_weapon_camo = 0;
}

static void save_config(void)
{
    char buf[8192];
    int n, i;

    if (!camo_valid_id(g_weapon_camo)) g_weapon_camo = 0;
    n = snprintf(buf, sizeof(buf),
        "# Weapon Camo mod configuration (client-side viewmodel camo)\r\n"
        "# weapon_camo: default camo for weapons without a per-weapon override\r\n"
        "# 0=Off, 1=Classic, 2=Snow, 3=Multicam, 4=Digital Urban, 5=Hex, 6=Choco,\r\n"
        "# 7=Snake, 8=Blue, 9=Red, 10=Autumn, 11=Gold, 12=Marine, 13=Winter.\r\n"
        "# Custom camos supplied by data mods use ids 14+ (listed below if loaded).\r\n"
        "# Per-weapon overrides use camo_<weapon>=<id>; 0 = Off for that weapon.\r\n"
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
    const char *camo_names[CAMO_ID_LIMIT];
    const char *override_names[CAMO_ID_LIMIT + 2];
    int max_id, n_camo, n_override, value, i;

    if (!g_host) return;
    max_id = camo_max_id();
    for (i = 0; i <= max_id; i++) camo_names[i] = camo_name_for_id(i);
    n_camo = max_id + 1;
    override_names[0] = "Default";
    override_names[1] = "Off";
    for (i = 1; i <= max_id; i++) override_names[i + 1] = camo_name_for_id(i);
    n_override = max_id + 2;

    value = g_weapon_camo;
    if (!camo_valid_id(value)) value = 0;
    if (value > max_id) value = max_id;
    if (g_host->ui_combo("Default weapon camo", &value, camo_names, n_camo))
        g_weapon_camo = value;
    g_host->ui_tooltip("Default camo for weapons without a per-weapon override.\n"
                       "Client-side viewmodel camo only; each player sees their own choice.\n"
                       "0 = off; custom camos from data mods appear after Winter.");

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
        if (ov < 0 || !camo_valid_id(ov)) sel = 0;
        else sel = ov + 1;
        if (sel >= n_override) sel = 0;
        snprintf(label, sizeof(label), "%s##camo%d", disp, i);
        g_host->ui_set_next_item_width(230.0f);
        g_host->ui_push_id(i);
        if (g_host->ui_combo(label, &sel, override_names, n_override))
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
    custom_camo_load_defs();
    load_config();
    camo_scan_weapon_table();
    camo_apply_all();
    mod_log("mw3toolkit: weapon_camo: mod initialized (default=%d, weapons=%d, custom_camos=%d)",
            g_weapon_camo, g_weapon_count, g_custom_count);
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
    custom_camo_load_defs();
    load_config();
    mod_log("mw3toolkit: weapon_camo: config reloaded (default=%d, overrides=%d, custom_camos=%d)",
            g_weapon_camo, g_pref_count, g_custom_count);
}

__declspec(dllexport) void mw3_mod_reset_defaults(void)
{
    g_weapon_camo = 0;
    g_pref_count = 0;
}
