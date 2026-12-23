/* SPDX-License-Identifier: Apache-2.0
 * munch_nw_bridge.c — 宿主 ANativeWindow 包装层实现（路径甲，EGL 上屏）
 *
 * 真机核查（r58）：legacy ANativeWindow_lock/unlockAndPost 在本机型 gralloc 下
 * 回报的窗口几何（h=2400）与 dmabuf 物理尺寸（1088x1200，半高）不一致，CPU 按
 * 报告几何填帧越界 SIGSEGV。故放弃 CPU 填 legacy buffer，改走标准 EGL：宿主
 * Surface 交 eglCreateWindowSurface，清色帧由 SurfaceFlinger/gralloc 管理 buffer
 * 尺寸，native 不自行按高度写像素。
 *
 * 接口保持不变：attach / detach / renderSolid / isAttached / geom。
 */
#include "munch_nw_bridge.h"

#include <errno.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>

#include <android/native_window.h>
#include <android/native_window_jni.h>
#include <android/log.h>
#include <jni.h>

#include <EGL/egl.h>
#include <GLES2/gl2.h>

#define NW_LOGI(...) __android_log_print(ANDROID_LOG_INFO,  "munch_nw", __VA_ARGS__)
#define NW_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "munch_nw", __VA_ARGS__)

static ANativeWindow *g_nw = NULL;
static EGLDisplay    g_dpy  = EGL_NO_DISPLAY;
static EGLSurface    g_surf = EGL_NO_SURFACE;
static EGLContext    g_ctx  = EGL_NO_CONTEXT;
static int           g_attached = 0;

int munch_nw_geom(int *width, int *height, int *stride, int *format)
{
    if (!g_nw) return -1;
    if (width)  *width  = ANativeWindow_getWidth(g_nw);
    if (height) *height = ANativeWindow_getHeight(g_nw);
    if (format) *format = ANativeWindow_getFormat(g_nw);
    if (stride) *stride = 0;
    return 0;
}

int munch_nw_attach(void *nw)
{
    if (!nw) return -EINVAL;
    if (g_nw) munch_nw_detach();
    g_nw = (ANativeWindow *)nw;
    ANativeWindow_acquire(g_nw);

    g_dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (g_dpy == EGL_NO_DISPLAY) { NW_LOGE("eglGetDisplay failed"); return -ENODEV; }

    EGLint maj = 0, min = 0;
    if (!eglInitialize(g_dpy, &maj, &min)) { NW_LOGE("eglInitialize failed"); return -ENODEV; }
    eglBindAPI(EGL_OPENGL_ES_API);

    static const EGLint cfg_a[] = {
        EGL_SURFACE_TYPE,    EGL_WINDOW_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
        EGL_NONE
    };
    EGLConfig ecfg = NULL;
    EGLint ncfg = 0;
    if (!eglChooseConfig(g_dpy, cfg_a, &ecfg, 1, &ncfg) || ncfg < 1) {
        NW_LOGE("eglChooseConfig failed"); return -EINVAL;
    }

    g_surf = eglCreateWindowSurface(g_dpy, ecfg, g_nw, NULL);
    if (g_surf == EGL_NO_SURFACE) { NW_LOGE("eglCreateWindowSurface failed 0x%x", eglGetError()); return -EINVAL; }

    static const EGLint ctx_a[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    g_ctx = eglCreateContext(g_dpy, ecfg, EGL_NO_CONTEXT, ctx_a);
    if (g_ctx == EGL_NO_CONTEXT) { NW_LOGE("eglCreateContext failed 0x%x", eglGetError()); return -EINVAL; }

    if (!eglMakeCurrent(g_dpy, g_surf, g_surf, g_ctx)) {
        NW_LOGE("eglMakeCurrent failed 0x%x", eglGetError()); return -EINVAL;
    }

    EGLint w = 0, h = 0;
    eglQuerySurface(g_dpy, g_surf, EGL_WIDTH,  &w);
    eglQuerySurface(g_dpy, g_surf, EGL_HEIGHT, &h);
    g_attached = 1;
    NW_LOGI("attach ok egl=%d.%d surf=%dx%d nw=%p", maj, min, w, h, (void *)g_nw);
    return 0;
}

int munch_nw_detach(void)
{
    if (g_nw == NULL && g_dpy == EGL_NO_DISPLAY) return -1;

    if (g_dpy != EGL_NO_DISPLAY) {
        eglMakeCurrent(g_dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (g_ctx  != EGL_NO_CONTEXT) eglDestroyContext(g_dpy, g_ctx);
        if (g_surf != EGL_NO_SURFACE) eglDestroySurface(g_dpy, g_surf);
        eglTerminate(g_dpy);
    }
    if (g_nw) ANativeWindow_release(g_nw);

    g_nw = NULL; g_dpy = EGL_NO_DISPLAY; g_surf = EGL_NO_SURFACE;
    g_ctx = EGL_NO_CONTEXT; g_attached = 0;
    return 0;
}

int munch_nw_is_attached(void)
{
    return g_attached;
}

int munch_nw_render_solid(uint32_t abgr)
{
    if (!g_attached) return -1;

    /* 传入 0xRRGGBB（A 字节忽略）；EGL 清色按 RGBA。 */
    GLfloat r = (GLfloat)((abgr >> 16) & 0xff) / 255.0f;
    GLfloat g = (GLfloat)((abgr >>  8) & 0xff) / 255.0f;
    GLfloat b = (GLfloat)( abgr        & 0xff) / 255.0f;

    NW_LOGI("render enter 0x%08x r=%.2f g=%.2f b=%.2f", abgr, r, g, b);

    glClearColor(r, g, b, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    GLint vp[4] = {0,0,0,0};
    glGetIntegerv(GL_VIEWPORT, vp);
    GLubyte px[4] = {0,0,0,0};
    glReadPixels(vp[2]/2, vp[3]/2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    NW_LOGI("viewport=%dx%d readback center RGBA=%d,%d,%d,%d", vp[2], vp[3], px[0], px[1], px[2], px[3]);

    if (!eglSwapBuffers(g_dpy, g_surf)) {
        NW_LOGE("eglSwapBuffers failed 0x%x", eglGetError());
        return -EIO;
    }
    NW_LOGI("render swap ok");
    return 0;
}

/* ---------------- JNI 导出（宿主 APK 壳进程内加载本 .so） ---------------- */

JNIEXPORT jint JNICALL
native_attach(JNIEnv *env, jobject thiz, jobject surface)
{
    (void)thiz;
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
    { "nativeIsAttached",  "()I",                     (void *)native_isAttached },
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
