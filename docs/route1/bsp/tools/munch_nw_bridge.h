/* SPDX-License-Identifier: Apache-2.0
 * munch_nw_bridge.h — 宿主 ANativeWindow 包装层（路径甲：APK JNI 取窗口）
 *
 * 职责：把宿主应用进程经 JNI 拿到的 ANativeWindow 接管下来，向 OH 侧帧泵
 * 暴露最小窗口面（几何查询 / 纯色帧上屏）。r58 起走 EGL 上屏（window surface
 * + clear + swapBuffers）；legacy lock/unlockAndPost 在本机型几何口径失真，已弃用。
 *
 * 背景（r55 真机核查）：纯 C native 进程无法自建图层；libgui 建层全 C++ mangled，
 * libnativewindow 无建层 C 接口。合法 Surface 由宿主应用进程创建，本层只做包装与转发。
 */
#ifndef MUNCH_NW_BRIDGE_H
#define MUNCH_NW_BRIDGE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 接管窗口（内部 acquire 一次）。nw 为 NULL 返回 -EINVAL；成功 0。 */
int munch_nw_attach(void *nw);

/* 释放当前窗口（release）。未接管返回 -1。 */
int munch_nw_detach(void);

/* 查询当前窗口几何；任一出参可 NULL。未接管返回 -1。 */
int munch_nw_geom(int *width, int *height, int *stride, int *format);

/* 经 EGL 清色帧上屏（0xRRGGBB 打包）。
 * 整窗 clear + swapBuffers；未接管或 EGL 失败返回负 errno。 */
int munch_nw_render_solid(uint32_t abgr);

/* 是否已接管窗口。1 = 是。 */
int munch_nw_is_attached(void);

#ifdef __cplusplus
}
#endif

#endif /* MUNCH_NW_BRIDGE_H */
