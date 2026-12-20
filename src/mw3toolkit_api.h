#ifndef MW3TOOLKIT_API_H
#define MW3TOOLKIT_API_H

#define MW3TOOLKIT_VERSION "1.4.0"
#ifdef MW3TOOLKIT_WINDOWS_PROXY
#define MW3TOOLKIT_EDITION "Windows"
#else
#define MW3TOOLKIT_EDITION "Linux"
#endif

struct mw3_config
{
    int fps;              /* 0 disables */
    float fov;            /* <= 0 disables */
    float weapon_fov;     /* <= 0 disables; 0 = follow world FOV */
    float sens_scale;     /* <= 0 disables */
    int ultrawide;        /* 1 = auto-enable on aspect > 16:9 */
    float aspect_override;/* > 0 overrides detected width/height ratio */
    int aniso;            /* anisotropic filtering 1..16; 0 = game default */
    int debug;            /* 1 = enable mw3toolkit.log; 0 = no log file writes */
    int log_verbose;      /* 1 = extra FOV/sensitivity/domain log detail (requires debug) */
};

#ifdef __cplusplus
extern "C" {
#endif

void mw3toolkit_get_config(struct mw3_config *out);
void mw3toolkit_set_config(const struct mw3_config *in);
int mw3toolkit_save_config_to_ini(void);
int mw3toolkit_reload_config_from_ini(void);
void mw3toolkit_log_str(const char *text);
void mw3toolkit_mods_draw_ui(void);
void mw3toolkit_mods_save_configs(void);
void mw3toolkit_mods_reload_configs(void);
void mw3toolkit_mods_reset_defaults(void);

/* Implemented in mw3toolkit_overlay.cpp. */
int mw3toolkit_overlay_early_init(void);
int mw3toolkit_overlay_game_ready(void);

#ifdef __cplusplus
}
#endif

#endif
