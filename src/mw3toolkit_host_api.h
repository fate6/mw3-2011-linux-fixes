#ifndef MW3TOOLKIT_HOST_API_H
#define MW3TOOLKIT_HOST_API_H

#include <stdint.h>

#define MW3_MOD_API_VERSION 2

typedef struct mw3_host_api
{
    uint32_t api_version;
    uint32_t struct_size;

    uint64_t game_base;
    uint64_t game_size;

    void (*log)(const char *text);

    /* UTF-8 path file helpers. read_file returns bytes read (0..cap-1) and
     * always NUL-terminates on success; -1 on failure. write_file returns
     * 1 on success, 0 on failure. */
    int (*read_file)(const char *path, char *buf, int cap);
    int (*write_file)(const char *path, const char *data, int len);

    /* ImGui controls; valid only while the host calls the mod's draw_ui. */
    void (*ui_separator_text)(const char *label);
    void (*ui_text)(const char *text);
    void (*ui_text_disabled)(const char *text);
    void (*ui_text_wrapped)(const char *text);
    int (*ui_checkbox)(const char *label, int *value);
    int (*ui_combo)(const char *label, int *current, const char *const *items, int count);
    int (*ui_button)(const char *label);
    int (*ui_slider_int)(const char *label, int *value, int min_value, int max_value,
                         const char *fmt);
    void (*ui_same_line)(void);
    void (*ui_tooltip)(const char *text);
    void (*ui_set_next_item_width)(float width);
    void (*ui_begin_child)(const char *id, float width, float height);
    void (*ui_end_child)(void);
    void (*ui_begin_disabled)(int disabled);
    void (*ui_end_disabled)(void);
    void (*ui_push_id)(int id);
    void (*ui_pop_id)(void);

    /* Graphics helper: creates an IDirect3DTexture9 from a top-down BGRA8
     * pixel buffer on the game's render thread. Returns the texture pointer
     * (usable as GfxImage.texture) or NULL if the D3D9 device is unavailable. */
    void *(*create_texture_bgra)(const unsigned char *pixels, int width, int height,
                                  int levels);

    /* External data-mod registry (mod.ini type=data). data_mod_get copies the
     * mod's ID, display name, directory and absolute config path. */
    int (*data_mod_count)(void);
    int (*data_mod_get)(int index, char *id, int id_cap, char *name, int name_cap,
                        char *dir, int dir_cap, char *config, int config_cap);
} mw3_host_api_t;

typedef int (*mw3_mod_init_fn)(const mw3_host_api_t *api, const char *mod_dir,
                               const char *config_path, const char *core_config_path);
typedef void (*mw3_mod_tick_fn)(void);
typedef void (*mw3_mod_draw_ui_fn)(void);
typedef void (*mw3_mod_save_config_fn)(void);
typedef void (*mw3_mod_reload_config_fn)(void);
typedef void (*mw3_mod_reset_defaults_fn)(void);

#endif
