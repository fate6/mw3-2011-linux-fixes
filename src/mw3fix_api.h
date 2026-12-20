#ifndef MW3FIX_API_H
#define MW3FIX_API_H

struct mw3_config
{
    int fps;              /* 0 disables */
    float fov;            /* <= 0 disables */
    float weapon_fov;     /* <= 0 disables; 0 = follow world FOV */
    float sens_scale;     /* <= 0 disables */
    int ultrawide;        /* 1 = auto-enable on aspect > 16:9 */
    float aspect_override;/* > 0 overrides detected width/height ratio */
    int aniso;            /* anisotropic filtering 1..16; 0 = game default */
    int debug;
};

#ifdef __cplusplus
extern "C" {
#endif

void mw3fix_get_config(struct mw3_config *out);
void mw3fix_set_config(const struct mw3_config *in);
int mw3fix_save_config_to_ini(void);
int mw3fix_reload_config_from_ini(void);
void mw3fix_log_str(const char *text);

/* Implemented in mw3fix_overlay.cpp. */
int mw3fix_overlay_early_init(void);
int mw3fix_overlay_game_ready(void);

#ifdef __cplusplus
}
#endif

#endif
