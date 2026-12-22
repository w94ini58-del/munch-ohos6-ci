#ifndef GFX_HOST_H
#define GFX_HOST_H

#include <stdint.h>

typedef void *(*gfx_sym_fn)(void *ns, const char *name);

int gfx_bootstrap(void **out_ns, void **out_dpy, void **out_cfg, void **out_ctx,
                  int *out_w, int *out_h);

gfx_sym_fn gfx_host_sym(void);

#endif
