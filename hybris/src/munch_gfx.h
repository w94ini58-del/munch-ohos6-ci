#ifndef MUNCH_GFX_H
#define MUNCH_GFX_H

#include <stdint.h>

#define MUNCH_GFX_MAX_BUFFERS 6

typedef struct munch_gfx munch_gfx;

typedef struct {
    int      index;
    int      failed;
    int      fd;
    int      stride;
    int      size;
    uint32_t rb;
    uint32_t fbo;
} munch_gfx_slot;

munch_gfx *munch_gfx_open(void *ns,
                          void *(*sym)(void *, const char *),
                          void *dpy, void *cfg, void *ctx,
                          int width, int height);

int munch_gfx_alloc_buffers(munch_gfx *g, int n);

const munch_gfx_slot *munch_gfx_slot_at(munch_gfx *g, int index);
int munch_gfx_count(munch_gfx *g);

int munch_gfx_bind(munch_gfx *g, int index);
int munch_gfx_flush(munch_gfx *g, int index, munch_gfx_slot *out);
int munch_gfx_read_pixel(munch_gfx *g, int index, int x, int y, unsigned char rgba[4]);

void munch_gfx_close(munch_gfx *g);

#endif
