/*
 * mw3fix.c - Modern Warfare 3 (2011) x64 helper embedded in Proton's winhttp.dll
 *
 * Provides:
 *   - the winhttp state-check workaround (in request.c)
 *   - configurable com_maxfps / cg_fov / mouse sensitivity scaling
 *   - anisotropic filtering via r_texFilterAnisoMax / r_texFilterAnisoMin
 *   - ultrawide aspect-ratio fix (3440x1440 / 21:9 etc.)
 *
 * Config file: mw3fix.ini next to winhttp.dll
 * Log file:    mw3fix.log  next to winhttp.dll
 *
 * The game-patching logic is derived from sperm's public iwm-tool.py,
 * Flawless Widescreen's MW3 module and the MW3 x64 reverse-engineering notes
 * from the MW32011NCP project.
 */

#include <stdarg.h>
#include <stdint.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "windows.h"
#include "mw3fix_api.h"

#define PATH_LEN 1024

static HINSTANCE g_winhttp;
static wchar_t g_ini_path[PATH_LEN];
static wchar_t g_log_path[PATH_LEN];
static int g_debug;
static LONG g_started;

static struct mw3_config g_cfg;
static int g_overlay_iat_status;

struct mw3_dvars
{
    void *fps;      /* com_maxfps */
    void *fov;      /* cg_fov    */
    void *yaw;      /* m_yaw     */
    void *pitch;    /* m_pitch   */
    void *gun_x;    /* cg_gun_x  */
    void *aniso_max;/* r_texFilterAnisoMax */
    void *aniso_min;/* r_texFilterAnisoMin */
    int fps_orig;
    int fps_orig_valid;
    float fov_orig;
    int fov_orig_valid;
    float gun_x_orig;
    int gun_x_orig_valid;
    int gun_x_lookup_done;
    int gun_x_active;
    int aniso_max_orig;
    int aniso_min_orig;
    int aniso_orig_valid;
    int aniso_lookup_done;
    int aniso_active;
    int aniso_last;
};

struct mw3_aspect
{
    BYTE *width;        /* screen width int  (0x14264dc60) */
    BYTE *height;       /* screen height int (0x14264dc64) */
    BYTE *mode;         /* mode dword        (0x14264dc84) */
    BYTE *aspect;       /* aspect float      (0x14264dc88) */
    BYTE *width_copy;   /* width copy        (0x141539ab0) */
    BYTE *height_copy;  /* height copy       (0x141539ab4) */
    BYTE *aspect_copy;  /* aspect copy       (0x141539ad0) */
    BYTE *temp_aspect;  /* FOV temp aspect   (0x1406bedb0) */
    int resolved;
};

struct mw3_state
{
    BYTE *base;
    size_t size;
    BYTE *text;
    size_t text_size;
    void *(*find_dvar)(const char *name);
    struct mw3_aspect aspect;
    int aspect_active_last;
};

static void path_next_to_dll(const wchar_t *name, wchar_t *out)
{
    DWORD n;
    wchar_t *p;

    out[0] = 0;
    n = GetModuleFileNameW(g_winhttp, out, PATH_LEN);
    if (!n || n >= PATH_LEN) { out[0] = 0; return; }

    p = wcsrchr(out, L'\\');
    if (!p) p = wcsrchr(out, L'/');
    if (!p) { out[0] = 0; return; }
    p[1] = 0;

    if (wcslen(out) + wcslen(name) + 1 >= PATH_LEN) { out[0] = 0; return; }
    wcscat(out, name);
}

static void log_msg(const char *fmt, ...)
{
    char buf[768];
    va_list va;
    HANDLE h;
    DWORD written;
    int n;

    if (!g_log_path[0]) return;

    va_start(va, fmt);
    n = vsnprintf(buf, sizeof(buf) - 2, fmt, va);
    va_end(va);
    if (n < 0) return;
    if (n > (int)sizeof(buf) - 3) n = (int)sizeof(buf) - 3;
    buf[n++] = '\r';
    buf[n++] = '\n';

    h = CreateFileW(g_log_path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                    NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    WriteFile(h, buf, (DWORD)n, &written, NULL);
    CloseHandle(h);
}

static void log_reset(void)
{
    HANDLE h;

    if (!g_log_path[0]) return;
    h = CreateFileW(g_log_path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                    NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
}

static char *trim(char *s)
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

#define MW3_CAMO_MAX_PREFS 128
#define MW3_CAMO_NAME_LEN 64

struct mw3_camo_pref
{
    char name[MW3_CAMO_NAME_LEN];
    int camo;
};

static struct mw3_camo_pref g_camo_prefs[MW3_CAMO_MAX_PREFS];
static int g_camo_pref_count;
static volatile LONG g_camo_prefs_rev = 1;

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

static void camo_pref_set(const char *name, int camo)
{
    int i;
    if (!name || !name[0]) return;
    for (i = 0; i < g_camo_pref_count; i++)
    {
        if (strcmp(g_camo_prefs[i].name, name) == 0)
        {
            if (camo < 0)
            {
                for (; i + 1 < g_camo_pref_count; i++)
                    g_camo_prefs[i] = g_camo_prefs[i + 1];
                g_camo_pref_count--;
            }
            else
            {
                if (camo > 13) camo = 13;
                g_camo_prefs[i].camo = camo;
            }
            InterlockedIncrement(&g_camo_prefs_rev);
            return;
        }
    }
    if (camo < 0 || g_camo_pref_count >= MW3_CAMO_MAX_PREFS) return;
    if (camo > 13) camo = 13;
    snprintf(g_camo_prefs[g_camo_pref_count].name, MW3_CAMO_NAME_LEN, "%s", name);
    g_camo_prefs[g_camo_pref_count].camo = camo;
    g_camo_pref_count++;
    InterlockedIncrement(&g_camo_prefs_rev);
}

static int camo_pref_get(const char *name)
{
    int i;
    if (!name || !name[0]) return -1;
    for (i = 0; i < g_camo_pref_count; i++)
    {
        if (strcmp(g_camo_prefs[i].name, name) == 0)
            return g_camo_prefs[i].camo;
    }
    return -1;
}

static void load_config(struct mw3_config *cfg)
{
    HANDLE h;
    char data[16384];
    DWORD got = 0;
    char *line;
    char *end;

    cfg->fps = 144;
    cfg->fov = 105.0f;
    cfg->weapon_fov = 80.0f;
    cfg->sens_scale = 0.1f;
    cfg->ultrawide = 1;
    cfg->aspect_override = 0.0f;
    cfg->aniso = 16;
    cfg->weapon_camo = 0;
    cfg->debug = 0;
    g_debug = 0;
    g_camo_pref_count = 0;
    InterlockedIncrement(&g_camo_prefs_rev);

    if (!g_ini_path[0]) return;
    h = CreateFileW(g_ini_path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                    NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    if (!ReadFile(h, data, sizeof(data) - 1, &got, NULL)) got = 0;
    CloseHandle(h);
    data[got] = 0;

    line = data;
    while (line && *line)
    {
        end = strchr(line, '\n');
        if (end) *end = 0;

        line = trim(line);
        if (*line && *line != '#' && *line != ';' && *line != '[')
        {
            char *eq = strchr(line, '=');
            if (eq)
            {
                char *key, *val;
                *eq = 0;
                key = trim(line);
                val = trim(eq + 1);
                if (key_is(key, "fps")) cfg->fps = atoi(val);
                else if (key_is(key, "fov")) cfg->fov = (float)atof(val);
                else if (key_is(key, "sens_scale")) cfg->sens_scale = (float)atof(val);
                else if (key_is(key, "ultrawide")) cfg->ultrawide = atoi(val) ? 1 : 0;
                else if (key_is(key, "aspect")) cfg->aspect_override = (float)atof(val);
                else if (key_is(key, "weapon_fov")) cfg->weapon_fov = (float)atof(val);
                else if (key_is(key, "aniso")) cfg->aniso = atoi(val);
                else if (key_is(key, "weapon_camo")) cfg->weapon_camo = atoi(val);
                else if (key_is(key, "debug")) { cfg->debug = atoi(val) ? 1 : 0; g_debug = cfg->debug; }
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

static float clamp_float(float v, float lo, float hi)
{
    if (!(v == v)) return lo; /* NaN */
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

void mw3fix_get_config(struct mw3_config *out)
{
    if (out) *out = g_cfg;
}

void mw3fix_set_config(const struct mw3_config *in)
{
    struct mw3_config c;

    if (!in) return;
    c = *in;
    if (c.fps < 0) c.fps = 0;
    if (c.fps > 1000) c.fps = 1000;
    c.fov = clamp_float(c.fov, 0.0f, 180.0f);
    c.weapon_fov = clamp_float(c.weapon_fov, 0.0f, 175.0f);
    c.sens_scale = clamp_float(c.sens_scale, 0.0f, 2.0f);
    c.ultrawide = c.ultrawide ? 1 : 0;
    c.aspect_override = clamp_float(c.aspect_override, 0.0f, 4.0f);
    if (c.aniso < 0) c.aniso = 0;
    if (c.aniso > 16) c.aniso = 16;
    if (c.weapon_camo < 0) c.weapon_camo = 0;
    if (c.weapon_camo > 15) c.weapon_camo = 15;
    c.debug = c.debug ? 1 : 0;
    g_cfg = c;
    g_debug = c.debug;
}

int mw3fix_save_config_to_ini(void)
{
    char buf[8192];
    int n, i;
    HANDLE h;
    DWORD written;

    if (!g_ini_path[0]) return 0;
    n = snprintf(buf, sizeof(buf),
        "# MW3 2011 Linux fix configuration (mw3fix.ini next to winhttp.dll)\r\n"
        "# 0 disables fps / fov / weapon_fov / sens_scale / ultrawide / aniso.\r\n"
        "# weapon_fov: viewmodel zoom via cg_gun_x pullback; 0 = follow world FOV (off).\r\n"
        "# aniso: anisotropic filtering 1..16 (r_texFilterAnisoMax/Min); 0 = game default.\r\n"
        "fps=%d\r\n"
        "fov=%.3f\r\n"
        "weapon_fov=%.3f\r\n"
        "sens_scale=%.3f\r\n"
        "ultrawide=%d\r\n"
        "aspect=%.7f\r\n"
        "aniso=%d\r\n"
        "weapon_camo=%d\r\n"
        "debug=%d\r\n",
        g_cfg.fps, g_cfg.fov, g_cfg.weapon_fov, g_cfg.sens_scale,
        g_cfg.ultrawide, g_cfg.aspect_override, g_cfg.aniso, g_cfg.weapon_camo, g_cfg.debug);
    if (n <= 0 || n >= (int)sizeof(buf)) return 0;
    for (i = 0; i < g_camo_pref_count; i++)
    {
        int r = snprintf(buf + n, sizeof(buf) - (size_t)n,
                         "camo_%s=%d\r\n", g_camo_prefs[i].name, g_camo_prefs[i].camo);
        if (r <= 0 || r >= (int)(sizeof(buf) - (size_t)n)) break;
        n += r;
    }

    h = CreateFileW(g_ini_path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                    NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    if (!WriteFile(h, buf, (DWORD)n, &written, NULL) || written != (DWORD)n)
    {
        CloseHandle(h);
        return 0;
    }
    CloseHandle(h);
    log_msg("mw3fix: config saved via API/overlay");
    return 1;
}

int mw3fix_reload_config_from_ini(void)
{
    struct mw3_config tmp;
    DWORD attr;

    if (!g_ini_path[0]) return 0;
    attr = GetFileAttributesW(g_ini_path);
    if (attr == INVALID_FILE_ATTRIBUTES) return 0;
    load_config(&tmp);
    mw3fix_set_config(&tmp);
    log_msg("mw3fix: config reloaded from ini");
    return 1;
}

void mw3fix_log_str(const char *text)
{
    log_msg("%s", text ? text : "");
}

static void get_module_range(struct mw3_state *st)
{
    IMAGE_DOS_HEADER *dos;
    IMAGE_NT_HEADERS *nt;
    IMAGE_SECTION_HEADER *sec;
    unsigned int i;

    st->base = (BYTE *)GetModuleHandleW(NULL);
    if (!st->base) return;
    dos = (IMAGE_DOS_HEADER *)st->base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) { st->base = NULL; return; }
    nt = (IMAGE_NT_HEADERS *)(st->base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) { st->base = NULL; return; }
    st->size = nt->OptionalHeader.SizeOfImage;

    sec = IMAGE_FIRST_SECTION(nt);
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++, sec++)
    {
        if (!memcmp(sec->Name, ".text", 5))
        {
            st->text = st->base + sec->VirtualAddress;
            st->text_size = sec->Misc.VirtualSize;
            break;
        }
    }
}

/* simple AOB scanner: "48 89 5C ?? ..." */
static int parse_pattern(const char *pat, BYTE *out, BYTE *mask, int max_len)
{
    int n = 0;
    const char *p = pat;

    while (*p && n < max_len)
    {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (*p == '?')
        {
            out[n] = 0;
            mask[n] = 0;
            n++;
            p++;
            if (*p == '?') p++;
        }
        else
        {
            char hex[3] = { 0, 0, 0 };
            hex[0] = *p++;
            if (*p && *p != ' ' && *p != '?') hex[1] = *p++;
            out[n] = (BYTE)strtoul(hex, NULL, 16);
            mask[n] = 1;
            n++;
        }
    }
    return n;
}

static BYTE *find_pattern(const struct mw3_state *st, const char *pat)
{
    BYTE bytes[128], mask[128];
    int len, k;
    BYTE *p;

    if (!st->text || !st->text_size) return NULL;
    len = parse_pattern(pat, bytes, mask, sizeof(bytes));
    if (len <= 0) return NULL;

    for (p = st->text; p + len <= st->text + st->text_size; p++)
    {
        if (mask[0] && p[0] != bytes[0]) continue;
        for (k = 0; k < len; k++)
        {
            if (mask[k] && p[k] != bytes[k]) break;
        }
        if (k == len) return p;
    }
    return NULL;
}

static int32_t read_i32(const void *addr)
{
    return *(const int32_t *)addr;
}

static float read_f32(const void *addr)
{
    return *(const float *)addr;
}

static void write_i32(void *addr, int32_t v)
{
    *(int32_t *)addr = v;
}

static void write_f32(void *addr, float v)
{
    *(float *)addr = v;
}

static BYTE *rip_target(BYTE *insn, int insn_len, int disp_off)
{
    int32_t disp = *(const int32_t *)(insn + disp_off);
    return insn + insn_len + disp;
}

static void resolve_aspect(struct mw3_state *st)
{
    BYTE *p;

    /* mov eax,[rdi+20]; ... mov [rip+width],eax; ... mov eax,[rdi+24]; mov [rip+height],eax */
    p = find_pattern(st, "8B 47 20 F3 0F 10 0D ?? ?? ?? ?? 89 05 ?? ?? ?? ?? "
                         "8B 47 24 89 05 ?? ?? ?? ??");
    if (p)
    {
        st->aspect.width = rip_target(p + 11, 6, 2);
        st->aspect.height = rip_target(p + 20, 6, 2);
        st->aspect.mode = st->aspect.width + 0x24;
        st->aspect.aspect = st->aspect.width + 0x28;
    }

    /* function copying width/height/aspect into the UI/display struct */
    p = find_pattern(st, "8B 05 ?? ?? ?? ?? 89 01 8B 05 ?? ?? ?? ?? 89 02 "
                         "F3 0F 10 05 ?? ?? ?? ?? F3 41 0F 11 00");
    if (p)
    {
        st->aspect.width_copy = rip_target(p, 6, 2);
        st->aspect.height_copy = rip_target(p + 8, 6, 2);
        st->aspect.aspect_copy = rip_target(p + 16, 8, 4);
    }

    /* FOV scale temp copied from the aspect global */
    p = find_pattern(st, "48 83 EC 38 0F 29 74 24 20 4C 8D 0D ?? ?? ?? ?? "
                         "0F 28 F1 4C 8D 05 ?? ?? ?? ?? F3 0F 10 0D ?? ?? ?? ?? "
                         "0F 28 C6 F3 0F 59 0D ?? ?? ?? ??");
    if (p)
    {
        st->aspect.temp_aspect = rip_target(p + 26, 8, 4);
    }
    if (!st->aspect.temp_aspect)
    {
        /* single-player iw5sp has a slightly different FOV wrapper prologue */
        p = find_pattern(st, "F3 0F 10 0D ?? ?? ?? ?? 4C 8D 0D ?? ?? ?? ?? "
                             "F3 0F 59 0D ?? ?? ?? ??");
        if (p) st->aspect.temp_aspect = rip_target(p, 8, 4);
    }

    if (st->aspect.width && st->aspect.height && st->aspect.mode &&
        st->aspect.aspect && st->aspect.width_copy && st->aspect.height_copy &&
        st->aspect.aspect_copy && st->aspect.temp_aspect)
    {
        st->aspect.resolved = 1;
        log_msg("mw3fix: aspect globals resolved: w=%p h=%p aspect=%p copy=%p temp=%p",
                st->aspect.width, st->aspect.height, st->aspect.aspect,
                st->aspect.aspect_copy, st->aspect.temp_aspect);
    }
    else
    {
        log_msg("mw3fix: WARNING: aspect signature scan failed (aspect fix disabled)");
    }
}

static void resolve_dvars(struct mw3_state *st)
{
    BYTE *p;

    p = find_pattern(st, "48 89 5C 24 18 57 48 83 EC 20 48 89 6C 24 30 48 8B F9");
    if (!p)
    {
        log_msg("mw3fix: WARNING: Dvar_FindVar signature not found (dvar features disabled)");
        return;
    }
    st->find_dvar = (void *(*)(const char *))p;
    log_msg("mw3fix: Dvar_FindVar resolved at %p", p);
}

static int read_numeric_dvar(BYTE *p)
{
    if (p[0x0C] == 1) return (int)(read_f32(p + 0x10) + 0.5f);
    return read_i32(p + 0x10);
}

static void write_numeric_dvar(BYTE *p, int v)
{
    if (p[0x0C] == 1) write_f32(p + 0x10, (float)v);
    else write_i32(p + 0x10, v);
    p[0x0D] = 1;
}

static void apply_dvars(struct mw3_state *st, const struct mw3_config *cfg,
                        struct mw3_dvars *d, int *last_fps, int *fov_active,
                        int *sens_active, int verbose)
{
    BYTE *fps = NULL, *fov = NULL;
    void *ptrs[2];
    int i;

    if (!st->find_dvar) return;

    if (!d->fps && cfg->fps > 0)
    {
        d->fps = st->find_dvar("com_maxfps");
        if (d->fps)
        {
            if (!d->fps_orig_valid)
            {
                d->fps_orig = read_i32((BYTE *)d->fps + 0x10);
                d->fps_orig_valid = 1;
            }
            if (verbose) log_msg("mw3fix: found com_maxfps dvar at %p", d->fps);
        }
    }
    if (!d->fov && cfg->fov > 0.0f)
    {
        d->fov = st->find_dvar("cg_fov");
        if (d->fov)
        {
            if (!d->fov_orig_valid)
            {
                d->fov_orig = read_f32((BYTE *)d->fov + 0x10);
                d->fov_orig_valid = 1;
            }
            if (verbose) log_msg("mw3fix: found cg_fov dvar at %p", d->fov);
        }
    }
    if (!d->yaw && cfg->sens_scale > 0.0f)
    {
        d->yaw = st->find_dvar("m_yaw");
        if (d->yaw && verbose) log_msg("mw3fix: found m_yaw dvar at %p", d->yaw);
    }
    if (!d->pitch && cfg->sens_scale > 0.0f)
    {
        d->pitch = st->find_dvar("m_pitch");
        if (d->pitch && verbose) log_msg("mw3fix: found m_pitch dvar at %p", d->pitch);
    }
    if (!d->gun_x && cfg->weapon_fov > 1.0f)
    {
        d->gun_x = st->find_dvar("cg_gun_x");
        if (d->gun_x)
        {
            if (!d->gun_x_orig_valid)
            {
                d->gun_x_orig = read_f32((BYTE *)d->gun_x + 0x10);
                d->gun_x_orig_valid = 1;
            }
            if (verbose)
                log_msg("mw3fix: found cg_gun_x dvar at %p (default %d/1000)",
                        d->gun_x, (int)(d->gun_x_orig * 1000.0f));
        }
        else if (!d->gun_x_lookup_done)
        {
            log_msg("mw3fix: WARNING: cg_gun_x dvar not found (weapon_fov unavailable)");
        }
        d->gun_x_lookup_done = 1;
    }
    if (!d->aniso_lookup_done && cfg->aniso > 0)
    {
        d->aniso_max = st->find_dvar("r_texFilterAnisoMax");
        d->aniso_min = st->find_dvar("r_texFilterAnisoMin");
        if (d->aniso_max && d->aniso_min)
        {
            d->aniso_max_orig = read_numeric_dvar((BYTE *)d->aniso_max);
            d->aniso_min_orig = read_numeric_dvar((BYTE *)d->aniso_min);
            d->aniso_orig_valid = 1;
            if (verbose)
                log_msg("mw3fix: found r_texFilterAnisoMax/Min dvars at %p/%p (defaults %d/%d)",
                        d->aniso_max, d->aniso_min,
                        d->aniso_max_orig, d->aniso_min_orig);
        }
        else
        {
            log_msg("mw3fix: WARNING: anisotropic filtering dvars not found (r_texFilterAnisoMax/Min)");
        }
        d->aniso_lookup_done = 1;
    }

    if (d->fps)
    {
        fps = (BYTE *)d->fps;
        if (cfg->fps > 0)
        {
            if (fps[0x0C] == 5)
            {
                int cur = read_i32(fps + 0x10);
                if (cur != cfg->fps)
                {
                    int maxv = read_i32(fps + 0x44);
                    if (maxv < cfg->fps)
                    {
                        write_i32(fps + 0x44, cfg->fps > 1000 ? cfg->fps : 1000);
                        if (g_debug) log_msg("mw3fix: widened com_maxfps domain max from %d", maxv);
                    }
                    write_i32(fps + 0x10, cfg->fps);
                    fps[0x0D] = 1;
                    if (*last_fps != cfg->fps)
                    {
                        log_msg("mw3fix: com_maxfps set to %d (was %d)", cfg->fps, cur);
                        *last_fps = cfg->fps;
                    }
                }
            }
            else if (verbose) log_msg("mw3fix: WARNING: com_maxfps type is %u (expected 5)", fps[0x0C]);
        }
        else if (*last_fps > 0 && d->fps_orig_valid)
        {
            if (read_i32(fps + 0x10) != d->fps_orig)
            {
                write_i32(fps + 0x10, d->fps_orig);
                fps[0x0D] = 1;
                log_msg("mw3fix: com_maxfps restored to %d", d->fps_orig);
            }
            *last_fps = 0;
        }
    }

    if (d->fov)
    {
        fov = (BYTE *)d->fov;
        if (fov[0x0C] == 1)
        {
            if (cfg->fov > 0.0f)
            {
                float cur = read_f32(fov + 0x10);
                if (cur != cfg->fov && g_debug)
                    log_msg("mw3fix: cg_fov set to %d/1000 (was %d/1000)",
                            (int)(cfg->fov * 1000.0f), (int)(cur * 1000.0f));
                /* the game resets cg_fov; refresh it every loop like iwm-tool */
                write_f32(fov + 0x10, cfg->fov);
                *fov_active = 1;
            }
            else if (*fov_active && d->fov_orig_valid)
            {
                float cur = read_f32(fov + 0x10);
                if (cur != d->fov_orig)
                {
                    write_f32(fov + 0x10, d->fov_orig);
                    log_msg("mw3fix: cg_fov restored to %d/1000", (int)(d->fov_orig * 1000.0f));
                }
                *fov_active = 0;
            }
        }
    }

    if (d->aniso_max && d->aniso_min)
    {
        BYTE *amax = (BYTE *)d->aniso_max, *amin = (BYTE *)d->aniso_min;

        if (cfg->aniso > 0)
        {
            int want = cfg->aniso > 16 ? 16 : cfg->aniso;
            int cur_max = read_numeric_dvar(amax);
            int cur_min = read_numeric_dvar(amin);

            if (cur_max != want) write_numeric_dvar(amax, want);
            if (cur_min != want) write_numeric_dvar(amin, want);
            if (d->aniso_last != want)
            {
                log_msg("mw3fix: anisotropic filtering set to %dx (r_texFilterAnisoMax/Min; was %d/%d)",
                        want, d->aniso_max_orig, d->aniso_min_orig);
                d->aniso_last = want;
            }
            d->aniso_active = 1;
        }
        else if (d->aniso_active)
        {
            if (d->aniso_orig_valid)
            {
                write_numeric_dvar(amax, d->aniso_max_orig);
                write_numeric_dvar(amin, d->aniso_min_orig);
                log_msg("mw3fix: anisotropic filtering restored to game defaults (%d/%d)",
                        d->aniso_max_orig, d->aniso_min_orig);
            }
            d->aniso_active = 0;
            d->aniso_last = 0;
        }
    }

    if (d->gun_x)
    {
        BYTE *p = (BYTE *)d->gun_x;
        if (p[0x0C] == 1)
        {
            float world_fov = cfg->fov > 1.0f ? cfg->fov : 65.0f;
            float weapon_fov = cfg->weapon_fov;
            int want_active = 0;
            float adj = 0.0f;

            if (weapon_fov > 1.0f && weapon_fov < 175.0f && world_fov > weapon_fov + 0.5f)
            {
                double wt = tan((double)world_fov * 0.5 * 3.14159265358979323846 / 180.0);
                double ft = tan((double)weapon_fov * 0.5 * 3.14159265358979323846 / 180.0);
                double k = (ft > 0.001) ? wt / ft : 1.0;
                adj = -(float)((k - 1.0) * 10.0);
                if (adj < -12.0f) adj = -12.0f;
                want_active = 1;
            }
            if (want_active)
            {
                float want = d->gun_x_orig + adj;
                float cur = read_f32(p + 0x10);
                if (cur != want)
                {
                    write_f32(p + 0x10, want);
                    p[0x0D] = 1;
                    if (!d->gun_x_active)
                        log_msg("mw3fix: viewmodel FOV compensation via cg_gun_x: world=%d/1000 weapon=%d/1000 -> cg_gun_x=%d/1000",
                                (int)(world_fov * 1000.0f), (int)(weapon_fov * 1000.0f),
                                (int)(want * 1000.0f));
                }
                d->gun_x_active = 1;
            }
            else if (d->gun_x_active)
            {
                write_f32(p + 0x10, d->gun_x_orig);
                p[0x0D] = 1;
                d->gun_x_active = 0;
                log_msg("mw3fix: viewmodel cg_gun_x restored to %d/1000",
                        (int)(d->gun_x_orig * 1000.0f));
            }
        }
    }

    if (cfg->sens_scale > 0.0f)
    {
        ptrs[0] = d->yaw;
        ptrs[1] = d->pitch;
        for (i = 0; i < 2; i++)
        {
            BYTE *p = (BYTE *)ptrs[i];
            float cur, reset, base, want;
            if (!p || p[0x0C] != 1) continue;
            cur = read_f32(p + 0x10);
            reset = read_f32(p + 0x30);
            base = reset < 0.0f ? -reset : reset;
            if (!(base > 0.00001f && base < 1000.0f)) base = 0.022f;
            want = (cur < 0.0f ? -1.0f : 1.0f) * base * cfg->sens_scale;
            if (cur != want)
            {
                write_f32(p + 0x10, want);
                p[0x0D] = 1;
                if (g_debug && verbose)
                    log_msg("mw3fix: %s sensitivity scaled to %d/1000000", i ? "m_pitch" : "m_yaw",
                            (int)(want * 1000000.0f));
            }
        }
        if (d->yaw || d->pitch) *sens_active = 1;
    }
    else if (*sens_active)
    {
        ptrs[0] = d->yaw;
        ptrs[1] = d->pitch;
        for (i = 0; i < 2; i++)
        {
            BYTE *p = (BYTE *)ptrs[i];
            float cur, reset, base, want;
            if (!p || p[0x0C] != 1) continue;
            cur = read_f32(p + 0x10);
            reset = read_f32(p + 0x30);
            base = reset < 0.0f ? -reset : reset;
            if (!(base > 0.00001f && base < 1000.0f)) base = 0.022f;
            want = (cur < 0.0f ? -1.0f : 1.0f) * base;
            if (cur != want)
            {
                write_f32(p + 0x10, want);
                p[0x0D] = 1;
            }
        }
        log_msg("mw3fix: mouse sensitivity restored to stock");
        *sens_active = 0;
    }
}

static void restore_aspect(struct mw3_state *st)
{
    struct mw3_aspect *a = &st->aspect;
    int w, h, mode;
    float aspect, scale, scale2;

    if (!a->resolved) { st->aspect_active_last = 0; return; }
    w = read_i32(a->width);
    h = read_i32(a->height);
    if (w < 320 || w > 16384 || h < 200 || h > 16384)
    {
        w = read_i32(a->width_copy);
        h = read_i32(a->height_copy);
    }
    if (w < 320 || w > 16384 || h < 200 || h > 16384)
    {
        st->aspect_active_last = 0;
        return;
    }
    aspect = (float)w / (float)h;
    scale = (float)h * aspect / (float)w; /* == 1.0 */
    mode = read_i32(a->mode);
    scale2 = (mode == 2) ? 1.0f : scale;

    write_f32(a->aspect, aspect);
    write_f32(a->aspect + 4, scale);
    write_f32(a->aspect + 8, scale2);
    write_f32(a->aspect_copy, aspect);
    write_f32(a->aspect_copy + 4, scale);
    write_f32(a->aspect_copy + 8, scale2);
    write_f32(a->temp_aspect, aspect);

    st->aspect_active_last = 0;
    log_msg("mw3fix: ultrawide aspect restored: %dx%d -> aspect %d/1000 (mode=%d scale=%d/1000)",
            w, h, (int)(aspect * 1000.0f), mode, (int)(scale * 1000.0f));
}

static void apply_aspect(struct mw3_state *st, const struct mw3_config *cfg)
{
    struct mw3_aspect *a = &st->aspect;
    int w, h, mode;
    float aspect, scale, scale2;

    if (!a->resolved) return;
    if (!cfg->ultrawide)
    {
        if (st->aspect_active_last) restore_aspect(st);
        return;
    }

    w = read_i32(a->width);
    h = read_i32(a->height);
    if (w < 320 || w > 16384 || h < 200 || h > 16384)
    {
        w = read_i32(a->width_copy);
        h = read_i32(a->height_copy);
    }
    if (w < 320 || w > 16384 || h < 200 || h > 16384) return;

    if (cfg->aspect_override > 0.0f)
        aspect = cfg->aspect_override;
    else
        aspect = (float)w / (float)h;

    if (cfg->aspect_override <= 0.0f && aspect <= 1.85f)
    {
        if (st->aspect_active_last) restore_aspect(st);
        return;
    }

    scale = (float)h * aspect / (float)w;
    mode = read_i32(a->mode);
    scale2 = (mode == 2) ? 1.0f : scale;

    write_f32(a->aspect, aspect);
    write_f32(a->aspect + 4, scale);
    write_f32(a->aspect + 8, scale2);
    write_f32(a->aspect_copy, aspect);
    write_f32(a->aspect_copy + 4, scale);
    write_f32(a->aspect_copy + 8, scale2);
    write_f32(a->temp_aspect, aspect);

    if (!st->aspect_active_last)
    {
        st->aspect_active_last = 1;
        log_msg("mw3fix: ultrawide aspect applied: %dx%d -> aspect %d/1000 (mode=%d scale=%d/1000)",
                w, h, (int)(aspect * 1000.0f), mode, (int)(scale * 1000.0f));
    }
}

typedef void (*mw3_draw_model_fn)(int, void *, void *, void *, int);
typedef void (*mw3_quat_matrix_fn)(void *, float *);

static void *g_orig_draw_model;
static void *g_orig_quat_matrix;
static float *g_fov_factor;
static volatile LONG g_in_viewmodel_draw;

/* Called in place of the renderer's quaternion->3x3 conversion.  While the
 * viewmodel is being submitted, scale camera-space X/Y (and the X/Y origin)
 * so its projection matches weapon_fov instead of the world FOV. */
static void weapon_fov_quat_hook(void *transform, float *mat)
{
    float factor, world_tan, weapon_fov, weapon_tan, k;

    ((mw3_quat_matrix_fn)g_orig_quat_matrix)(transform, mat);
    if (!g_in_viewmodel_draw || !g_fov_factor) return;

    weapon_fov = g_cfg.weapon_fov; /* live value from ini/overlay */
    if (!(weapon_fov > 1.0f && weapon_fov < 175.0f)) return;
    weapon_tan = (float)tan((double)weapon_fov * 0.5 * 3.14159265358979323846 / 180.0);
    if (!(weapon_tan > 0.05f && weapon_tan < 20.0f)) return;

    factor = *g_fov_factor;
    if (!(factor > 0.01f && factor < 20.0f)) return;
    world_tan = factor * 0.63707024f; /* tan(65 / 2 degrees) */
    if (world_tan <= weapon_tan) return; /* ADS/zoom: keep aligned */

    k = world_tan / weapon_tan;
    if (k > 8.0f) k = 8.0f;
    if (k <= 1.0001f) return;

    /* Matrix is column-major 3x3: row X = {0,3,6}, row Y = {1,4,7}. */
    mat[0] *= k; mat[3] *= k; mat[6] *= k;
    mat[1] *= k; mat[4] *= k; mat[7] *= k;
    ((float *)transform)[4] *= k; /* origin X (offset 0x10) */
    ((float *)transform)[5] *= k; /* origin Y (offset 0x14) */
}

/* Called in place of the game's viewmodel submission function. */
static void weapon_fov_draw_hook(int a1, void *transform, void *a3, void *a4, int a5)
{
    g_in_viewmodel_draw = 1;
    ((mw3_draw_model_fn)g_orig_draw_model)(a1, transform, a3, a4, a5);
    g_in_viewmodel_draw = 0;
}

static int rel32_ok(BYTE *from, void *to)
{
    intptr_t d = (BYTE *)to - (from + 5);
    return d > -0x70000000 && d < 0x70000000;
}

static BYTE *alloc_near(BYTE *site, size_t size)
{
    SYSTEM_INFO si;
    uintptr_t base, gran, off;
    void *p;

    GetSystemInfo(&si);
    gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    base = ((uintptr_t)site + gran - 1) & ~(gran - 1);

    for (off = 0x100000; off < 0x70000000; off += 0x100000)
    {
        p = VirtualAlloc((void *)(base + off), size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) { if (rel32_ok(site, p)) return (BYTE *)p; VirtualFree(p, 0, MEM_RELEASE); }
        if (base > off)
        {
            p = VirtualAlloc((void *)((base - off) & ~(gran - 1)), size,
                             MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
            if (p) { if (rel32_ok(site, p)) return (BYTE *)p; VirtualFree(p, 0, MEM_RELEASE); }
        }
    }
    return NULL;
}

static void write_jmp_stub(BYTE *p, void *fn)
{
    uint64_t a = (uint64_t)(uintptr_t)fn;
    /* Use r11 as the scratch register so trampolines do not clobber rax;
     * the viewmodel update prologue (mov rax, rsp) relies on rax. */
    p[0] = 0x49; p[1] = 0xBB;
    memcpy(p + 2, &a, 8);
    p[10] = 0x41; p[11] = 0xFF; p[12] = 0xE3;
}

static int patch_call_site(BYTE *site, BYTE *tramp)
{
    DWORD old_protect;
    int32_t rel;

    if (!rel32_ok(site, tramp)) return 0;
    rel = (int32_t)(tramp - (site + 5));
    if (!VirtualProtect(site, 5, PAGE_EXECUTE_READWRITE, &old_protect)) return 0;
    site[0] = 0xE8;
    memcpy(site + 1, &rel, 4);
    VirtualProtect(site, 5, old_protect, &old_protect);
    FlushInstructionCache(GetCurrentProcess(), site, 5);
    return 1;
}

static void install_weapon_fov_hooks(struct mw3_state *st, int is_mp, const struct mw3_config *cfg)
{
    /* The previous transform-scaling implementation altered an engine
     * orientation shared with angle extraction and a world-space origin,
     * which made the viewmodel disappear.  weapon_fov is now implemented
     * safely via the cg_gun_x dvar pullback in apply_dvars(); no game code
     * call sites are patched here. */
    (void)st; (void)is_mp; (void)cfg;
    log_msg("mw3fix: weapon FOV split uses cg_gun_x pullback (viewmodel code hooks disabled)");
}


#ifdef MW3FIX_MODLOADER
/*
 * Modloader: per-weapon camo system.
 *
 * MW3 keeps per-camo viewmodel models in weaponDef.gunXModel
 * (weaponDef+0x8, array of XModel*, entries named viewmodel_*_iw5[_camo])
 * and per-camo world models in weaponDef.worldModel (weaponDef+0x2f0,
 * entries named weapon_*_iw5[_camo]).  Survival ships the camo models for
 * all primary weapons, but the runtime weaponDef points index 0 at the base
 * viewmodel.  For each camo-capable weapon this module saves the original
 * gunXModel[0] pointer and points it at the selected camo entry; untouched
 * camo indices keep dropped/picked-up weapons' own camo.  worldModel is left
 * untouched so enemy/AI and world pickup guns do not inherit the player's
 * selected camo.
 *
 * Per-weapon choices live in a preference table keyed by the weapon's
 * iw5_*_mp name and are saved as `camo_<weapon>=<index>` in mw3fix.ini.
 * A weapon without an explicit preference follows the global weapon_camo.
 */
#define CAMO_MAX_WEAPON_BASE 256
#define CAMO_MAX_WEAPONS 128
#define CAMO_RESCAN_TICKS 5

typedef char *(*mw3_weapon_name_fn)(uint32_t, unsigned char, char *, int);

struct camo_weapon_entry
{
    int base;
    int valid;
    uint64_t wd;
    uintptr_t gx;
    uint64_t orig_gx;
    int has_world;
    uintptr_t world;
    uint64_t orig_world;
    char name[MW3_CAMO_NAME_LEN];
};

static struct camo_weapon_entry g_camo_weapons[CAMO_MAX_WEAPONS];
static int g_camo_weapon_count;
static mw3_weapon_name_fn g_camo_name_builder;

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

/* gunXModel/worldModel entries are XModel* directly; XModel.name is at +0. */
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
    if (g_camo_name_builder)
    {
        char buf[128];
        size_t i;
        const char *src;
        buf[0] = 0;
        g_camo_name_builder((uint32_t)base, 0, buf, (int)sizeof(buf));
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
    for (i = 0; i < g_camo_weapon_count; i++)
        if (strcmp(g_camo_weapons[i].name, name) == 0) return i;
    return -1;
}

static void camo_scan_weapon_table(struct mw3_state *st)
{
    uintptr_t table = (uintptr_t)(st->base + 0x4e8e60);
    int base, seen = 0, prev_count = g_camo_weapon_count;
    int i;

    for (i = 0; i < g_camo_weapon_count; i++) g_camo_weapons[i].valid = 0;
    if ((size_t)0x4e8e60 + CAMO_MAX_WEAPON_BASE * 8 <= st->size &&
        camo_range_readable((const void *)table, CAMO_MAX_WEAPON_BASE * 8))
    {
        for (base = 1; base < CAMO_MAX_WEAPON_BASE; base++)
        {
            uint64_t wd = 0, gx = 0, orig = 0, wptr = 0, orig_world = 0;
            char n0[80], wname[80], name[MW3_CAMO_NAME_LEN];
            int k, has_camo = 0, has_world = 0, idx;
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

            if (camo_read_u64((uintptr_t)(wd + 0x2f0), &wptr) && wptr &&
                camo_range_readable((const void *)(uintptr_t)wptr, 0x80) &&
                camo_read_u64((uintptr_t)wptr, &orig_world) && orig_world)
            {
                wname[0] = 0;
                if (camo_read_asset_name(orig_world, wname, sizeof(wname)) &&
                    strncmp(wname, "weapon_", 7) == 0)
                    has_world = 1;
            }

            camo_make_weapon_name(base, name, sizeof(name));
            idx = camo_weapon_index_by_name(name);
            if (idx < 0)
            {
                if (g_camo_weapon_count >= CAMO_MAX_WEAPONS) continue;
                idx = g_camo_weapon_count++;
                memset(&g_camo_weapons[idx], 0, sizeof(g_camo_weapons[idx]));
                snprintf(g_camo_weapons[idx].name, sizeof(g_camo_weapons[idx].name), "%s", name);
                g_camo_weapons[idx].base = base;
                g_camo_weapons[idx].wd = wd;
                g_camo_weapons[idx].gx = (uintptr_t)gx;
                g_camo_weapons[idx].orig_gx = orig;
                g_camo_weapons[idx].has_world = has_world;
                g_camo_weapons[idx].world = has_world ? (uintptr_t)wptr : 0;
                g_camo_weapons[idx].orig_world = has_world ? orig_world : 0;
            }
            else
            {
                e = &g_camo_weapons[idx];
                /* Keep the saved original index-0 pointers while this same
                 * weaponDef is live; only refresh them if the game supplied a
                 * new weaponDef/gunXModel allocation (e.g. after a map load). */
                if (e->wd != wd || e->gx != (uintptr_t)gx || e->base != base)
                {
                    e->base = base;
                    e->wd = wd;
                    e->gx = (uintptr_t)gx;
                    e->orig_gx = orig;
                }
                if (has_world)
                {
                    if (!e->has_world || e->world != (uintptr_t)wptr)
                    {
                        e->orig_world = orig_world;
                        e->has_world = 1;
                        e->world = (uintptr_t)wptr;
                    }
                }
                else
                {
                    e->has_world = 0;
                    e->world = 0;
                    e->orig_world = 0;
                }
            }
            g_camo_weapons[idx].valid = 1;
            seen++;
        }
    }
    if (seen != prev_count)
        log_msg("mw3fix: modloader: camo scan found %d camo-capable weapons (total %d)", seen, g_camo_weapon_count);
}

static void camo_write_ptr(uintptr_t addr, uint64_t value)
{
    DWORD old_protect;
    if (!camo_range_readable((const void *)addr, 8)) return;
    if (!VirtualProtect((void *)addr, 8, PAGE_EXECUTE_READWRITE, &old_protect)) return;
    *(uint64_t *)addr = value;
    VirtualProtect((void *)addr, 8, old_protect, &old_protect);
    FlushInstructionCache(GetCurrentProcess(), (void *)addr, 8);
}

static void camo_apply_all(struct mw3_state *st)
{
    int i, global = g_cfg.weapon_camo;
    (void)st;
    if (global < 0) global = 0;
    if (global > 13) global = 13;

    for (i = 0; i < g_camo_weapon_count; i++)
    {
        struct camo_weapon_entry *w = &g_camo_weapons[i];
        int ov, want, desired_applied = 0;
        uint64_t desired_gx, desired_world, cur = 0;

        if (!w->valid) continue;
        ov = camo_pref_get(w->name);
        want = ov >= 0 ? ov : global;
        if (want < 0) want = 0;
        if (want > 13) want = 13;

        /* Viewmodel [0] */
        desired_gx = w->orig_gx;
        if (want > 0)
        {
            uint64_t cand = 0;
            char cn[80];
            cn[0] = 0;
            if (camo_read_u64(w->gx + (uintptr_t)want * 8, &cand) && cand && cand != w->orig_gx &&
                camo_read_asset_name(cand, cn, sizeof(cn)) && strncmp(cn, "viewmodel_", 10) == 0)
                desired_gx = cand;
        }
        if (camo_read_u64(w->gx, &cur) && cur != desired_gx)
        {
            char oldn[80], newn[80];
            oldn[0] = newn[0] = 0;
            camo_read_asset_name(cur, oldn, sizeof(oldn));
            camo_read_asset_name(desired_gx, newn, sizeof(newn));
            camo_write_ptr(w->gx, desired_gx);
            desired_applied = 1;
            log_msg("mw3fix: modloader: camo %s viewmodel %s -> %s",
                    w->name, oldn[0] ? oldn : "?", newn[0] ? newn : "?");
        }

        /* Do not patch worldModel[0]: that table is shared by enemies, AI
         * and world pickups, so changing it gave every NPC the same camo.
         * gunXModel is the first-person viewmodel set only, so patching its
         * index 0 affects the local player's held viewmodel. */
        (void)desired_applied;
    }
}

static void install_modloader_hooks(struct mw3_state *st)
{
    if ((size_t)0x4e8e60 + 16 > st->size)
    {
        log_msg("mw3fix: modloader: weapon class table RVA outside module");
        return;
    }
    if ((size_t)0x21140 + 16 <= st->size)
        g_camo_name_builder = (mw3_weapon_name_fn)(st->base + 0x21140);
    g_camo_weapon_count = 0;
    camo_scan_weapon_table(st);
    camo_apply_all(st);
    log_msg("mw3fix: modloader: build active (per-weapon camo, global default=%d, weapons=%d)",
            g_cfg.weapon_camo, g_camo_weapon_count);
}

static void camo_tick(struct mw3_state *st)
{
    static int scan_counter;
    scan_counter++;
    if (scan_counter >= CAMO_RESCAN_TICKS)
    {
        scan_counter = 0;
        camo_scan_weapon_table(st);
    }
    camo_apply_all(st);
}

int mw3fix_camo_count(void)
{
    return g_camo_weapon_count;
}

int mw3fix_camo_info(int index, char *name, int name_cap, int *override)
{
    if (index < 0 || index >= g_camo_weapon_count) return 0;
    if (name && name_cap > 0)
        snprintf(name, (size_t)name_cap, "%s", g_camo_weapons[index].name);
    if (override) *override = camo_pref_get(g_camo_weapons[index].name);
    return 1;
}

void mw3fix_camo_set_override(int index, int override)
{
    if (index < 0 || index >= g_camo_weapon_count) return;
    camo_pref_set(g_camo_weapons[index].name, override);
}

void mw3fix_camo_reset_overrides(void)
{
    g_camo_pref_count = 0;
    InterlockedIncrement(&g_camo_prefs_rev);
}

#else
static void install_modloader_hooks(struct mw3_state *st)
{
    (void)st;
}
static void camo_tick(struct mw3_state *st)
{
    (void)st;
}
#endif

static DWORD WINAPI worker_thread(LPVOID arg)
{
    struct mw3_config cfg;
    struct mw3_state st;
    struct mw3_dvars dvars;
    wchar_t exe_path[PATH_LEN];
    wchar_t *exe_name;
    int last_fps = -1;
    int fov_active = 0;
    int sens_active = 0;
    int verbose = 1;

    (void)arg;
    Sleep(400); /* let the game initialize before touching anything */

    memset(&st, 0, sizeof(st));
    memset(&dvars, 0, sizeof(dvars));

    exe_path[0] = 0;
    GetModuleFileNameW(NULL, exe_path, PATH_LEN);
    exe_name = wcsrchr(exe_path, L'\\');
    if (!exe_name) exe_name = wcsrchr(exe_path, L'/');
    exe_name = exe_name ? exe_name + 1 : exe_path;
    if (_wcsicmp(exe_name, L"iw5mp.exe") != 0 && _wcsicmp(exe_name, L"iw5sp.exe") != 0)
    {
        return 0; /* not MW3; leave other processes alone */
    }

    if (!g_ini_path[0]) path_next_to_dll(L"mw3fix.ini", g_ini_path);
    if (!g_log_path[0]) path_next_to_dll(L"mw3fix.log", g_log_path);
    load_config(&g_cfg);
    cfg = g_cfg;
    log_msg("mw3fix: loaded in %ls (fps=%d fov=%d/1000 weapon_fov=%d/1000 sens_scale=%d/1000 "
            "ultrawide=%d aspect=%d/1000 aniso=%d weapon_camo=%d debug=%d)",
            exe_name, cfg.fps, (int)(cfg.fov * 1000.0f), (int)(cfg.weapon_fov * 1000.0f),
            (int)(cfg.sens_scale * 1000.0f), cfg.ultrawide,
            (int)(cfg.aspect_override * 1000.0f), cfg.aniso, cfg.weapon_camo, g_debug);
#ifdef MW3FIX_WINDOWS_PROXY
    log_msg("mw3fix: Windows proxy build (native winhttp forwarding; no Wine online fix)");
#else
    log_msg("mw3fix: winhttp online fix active (REQUEST_RESPONSE_STATE_REPLY_RECEIVED)");
#endif
    if (g_overlay_iat_status == 1)
        log_msg("mw3fix: overlay D3D9 IAT hook installed (Insert toggles live menu)");
    else if (g_overlay_iat_status == 0)
        log_msg("mw3fix: overlay unavailable (Direct3DCreate9 import hook not found)");
    else
        log_msg("mw3fix: overlay skipped (not a supported executable)");

    if (g_overlay_iat_status == 1)
    {
        log_msg("mw3fix: waiting for game first rendered frame before touching game memory");
        while (!mw3fix_overlay_game_ready())
            Sleep(100);
        log_msg("mw3fix: game rendering active; applying patches");
    }

    get_module_range(&st);
    if (!st.base)
    {
        log_msg("mw3fix: ERROR: could not parse main module PE headers");
        return 0;
    }
    log_msg("mw3fix: main module base=%p size=0x%x text=%p size=0x%x",
            st.base, (unsigned)st.size, st.text, (unsigned)st.text_size);

    resolve_dvars(&st);
    resolve_aspect(&st);
    install_weapon_fov_hooks(&st, _wcsicmp(exe_name, L"iw5mp.exe") == 0, &cfg);
    install_modloader_hooks(&st);

    for (;;)
    {
        cfg = g_cfg;
        if (st.find_dvar)
        {
            apply_dvars(&st, &cfg, &dvars, &last_fps, &fov_active, &sens_active, verbose);
            if (dvars.fps && dvars.fov && (cfg.sens_scale <= 0.0f || (dvars.yaw && dvars.pitch)))
                verbose = 0;
        }
        apply_aspect(&st, &cfg);
        camo_tick(&st);
        Sleep(100);
    }
    return 0;
}

void mw3fix_init(HINSTANCE hinst)
{
    HANDLE thread;

    if (InterlockedCompareExchange(&g_started, 1, 0) != 0) return;
    g_winhttp = hinst;
    path_next_to_dll(L"mw3fix.ini", g_ini_path);
    path_next_to_dll(L"mw3fix.log", g_log_path);
    log_reset();
    g_overlay_iat_status = mw3fix_overlay_early_init();
    thread = CreateThread(NULL, 0, worker_thread, NULL, 0, NULL);
    if (thread) CloseHandle(thread);
}
