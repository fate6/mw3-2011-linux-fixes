#ifndef MW3TOOLKIT_GFX_H
#define MW3TOOLKIT_GFX_H

#ifdef __cplusplus
extern "C" {
#endif

/* Create an IDirect3DTexture9 from top-down BGRA8 pixels. The call is
 * marshalled to the render thread and waits briefly for the next EndScene. */
void *mw3toolkit_gfx_create_texture_bgra(const unsigned char *pixels, int width,
                                         int height, int levels);

#ifdef __cplusplus
}
#endif

#endif
