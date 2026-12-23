/* SPDX-License-Identifier: Apache-2.0
 * munch_nw_bridge.c — 宿主 ANativeWindow 包装层实现（路径甲）
 *
 * 见 munch_nw_bridge.h。首期仅实现 legacy lock/unlockAndPost 纯色帧上屏与几何查询；
 * 帧泵接 OH 队列、fence 所有权、BH56 reserve 打包待 G5 运行时联调后补。
 */
#include "munch_nw_bridge.h"

#include <errno.h>
#include <string.h>
#include <stdint.h>

#include <android/native_window.h>
#include <android/native_window_jni.h>
#include <jni.h>

static ANativeWindow *g_nw = NULL;

int munch_nw_attach(void *nw)
{
    if (!nw) return -EINVAL;
    if (g_nw) ANativeWindow_release(g_nw);
    g_nw = (ANativeWindow *)nw;
    ANativeWindow_acquire(g_nw);
    return 0;
}

int munch_nw_detach(void)
{
    if (!g_nw) return -1;
    ANativeWindow_release(g_nw);
    g_nw = NULL;
    return 0;
}

int munch_nw_is_attached(void)
{
    return g_nw ? 1 : 0;
}

int munch_nw_geom(int *width, int *height, int *stride, int *format)
{
    if (!g_nw) return -1;
    if (width)  *width  = ANativeWindow_getWidth(g_nw);
    if (height) *height = ANativeWindow_getHeight(g_nw);
    if (format) *format = ANativeWindow_getFormat(g_nw);
    /* stride 需经 lock 缓冲取得；legacy 面无独立 getter，留 0 待联调补 */
    if (stride) *stride = 0;
    return 0;
}

int munch_nw_render_solid(uint32_t abgr)
{
    if (!g_nw) return -1;

    ANativeWindow_Buffer buf;
    int32_t rc = ANativeWindow_lock(g_nw, &buf, NULL);
    if (rc != 0 || buf.bits == NULL) return rc ? (int)rc : -EIO;

    /* ABGR8888：每像素 4 字节；stride 为像素行宽，可能 >= width。 */
    uint32_t *px = (uint32_t *)buf.bits;
    for (int y = 0; y < buf.height; ++y) {
        uint32_t *row = px + (size_t)y * buf.stride;
        for (int x = 0; x < buf.width; ++x) row[x] = abgr;
    }

    ANativeWindow_unlockAndPost(g_nw);
    return 0;
}

/* ---------------- JNI 导出（宿主 APK 壳进程内加载本 .so） ---------------- */

JNIEXPORT jint JNICALL
native_attach(JNIEnv *env, jobject thiz, jobject surface)
{
    (void)env; (void)thiz;
    if (!surface) return -EINVAL;
    ANativeWindow *nw = ANativeWindow_fromSurface(env, surface);
    if (!nw) return -EINVAL;
    return munch_nw_attach(nw);
}

JNIEXPORT jint JNICALL
native_detach(JNIEnv *env, jobject thiz)
{
    (void)env; (void)thiz;
    return munch_nw_detach();
}

JNIEXPORT jint JNICALL
native_renderSolid(JNIEnv *env, jobject thiz, jint abgr)
{
    (void)env; (void)thiz;
    return munch_nw_render_solid((uint32_t)abgr);
}

JNIEXPORT jint JNICALL
native_isAttached(JNIEnv *env, jobject thiz)
{
    (void)env; (void)thiz;
    return munch_nw_is_attached();
}

static const JNINativeMethod g_methods[] = {
    { "nativeAttach",   "(Landroid/view/Surface;)I", (void *)native_attach },
    { "nativeDetach",   "()I",                        (void *)native_detach },
    { "nativeRenderSolid", "(I)I",                   (void *)native_renderSolid },
    { "nativeIsAttached",  "()I",                    (void *)native_isAttached },
};

JNIEXPORT jint JNICALL
JNI_OnLoad(JavaVM *vm, void *reserved)
{
    (void)reserved;
    JNIEnv *env = NULL;
    if ((*vm)->GetEnv(vm, (void **)&env, JNI_VERSION_1_6) != JNI_OK) return -1;

    jclass cls = (*env)->FindClass(env, "com/munch/ohos/NwBridge");
    if (!cls) return -1;
    if ((*env)->RegisterNatives(env, cls, g_methods,
                                sizeof(g_methods) / sizeof(g_methods[0])) != JNI_OK) {
        return -1;
    }
    return JNI_VERSION_1_6;
}
