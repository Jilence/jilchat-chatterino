/*
 * jiltv-render C ABI. Apache-2.0. Called from the Qt GUI thread only.
 */
#ifndef JILTV_RENDER_H
#define JILTV_RENDER_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define JR_TEX_GLYPHS 0u
#define JR_TEX_IMAGES 1u
#define JR_TEX_FRAMES 2u
#define JR_TEX_STATICS 3u
#define JR_TEX_LUTS 4u

#define JR_WINDOW_WIN32 0u
#define JR_WINDOW_APPKIT 1u
#define JR_WINDOW_XLIB 2u
#define JR_WINDOW_WAYLAND 3u

#define JR_KIND_SOLID 0u
#define JR_KIND_GLYPH 1u
#define JR_KIND_IMAGE 2u
#define JR_KIND_FRAME 3u
#define JR_KIND_DECORATION 4u

#define JR_BLEND_SOURCE_OVER 0u
#define JR_BLEND_DESTINATION_OUT 1u

#define JR_GLYPH_SIDE 2048
#define JR_INITIAL_SIDE 512
#define JR_IMAGE_SIDE 4096
#define JR_STATICS_SIDE 1024
#define JR_LUT_ROWS 256
#define JR_PARAM_WIDTH 512
#define JR_MAX_JOBS 256

/* device pixels; uv in texels (decorations: uv[0] = job); color premultiplied
   rgba; meta = kind | clip index << 8 */
typedef struct JrInstance {
    float rect[4];
    uint16_t uv[4];
    uint8_t color[4];
    uint32_t meta;
} JrInstance;

typedef struct JrBatch {
    uint32_t first;
    uint32_t count;
    uint32_t blend;
} JrBatch;

typedef struct JrInfo {
    uint32_t backend; /* 1 dx12, 2 vulkan, 3 metal */
    uint32_t max_texture;
    char adapter_name[64];
} JrInfo;

typedef struct JrSurface JrSurface;

bool jr_available(JrInfo *info);
JrSurface *jr_surface_create(uint32_t kind, void *window, void *display,
                             uint32_t width, uint32_t height);
void jr_surface_destroy(JrSurface *surface);
void jr_surface_resize(JrSurface *surface, uint32_t width, uint32_t height);
bool jr_upload(uint32_t texture, uint32_t x, uint32_t y, uint32_t width,
               uint32_t height, uint32_t stride, const uint8_t *data);
bool jr_texture_resize(uint32_t texture, uint32_t width, uint32_t height,
                       bool keep);
bool jr_texture_size(uint32_t texture, uint32_t *width, uint32_t *height);
bool jr_decoration_params(const float *data, uint32_t floats);
/* 0 presented, 1 skipped, -1 failed */
int32_t jr_surface_render(JrSurface *surface, const JrInstance *instances,
                          uint32_t instance_count, const JrBatch *batches,
                          uint32_t batch_count, const float *clips,
                          uint32_t clip_count, const float *clear);
bool jr_render_offscreen(uint32_t width, uint32_t height,
                         const JrInstance *instances, uint32_t instance_count,
                         const JrBatch *batches, uint32_t batch_count,
                         const float *clips, uint32_t clip_count,
                         const float *clear, uint8_t *out);
void jr_release(void);

#ifdef __cplusplus
}
#endif

#endif
