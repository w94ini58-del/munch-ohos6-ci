package com.munch.ohos;

/**
 * NwBridge —— 宿主 APK 壳与 native 窗口包装层（libmunch_nw.so）的 JNI 对接面。
 *
 * 对应 native 导出（munch_nw_bridge.c）：
 *   nativeAttach(Surface)I / nativeDetach()I / nativeRenderSolid(I)I / nativeIsAttached()I
 *
 * 包名必须与 native JNI_OnLoad 里 FindClass("com/munch/ohos/NwBridge") 一致。
 */
public class NwBridge {

    static {
        System.loadLibrary("munch_nw");
    }

    /** 接管宿主 Surface（native 内部 acquire）。0 成功，负 errno 失败。 */
    public native int nativeAttach(android.view.Surface surface);

    /** 释放当前窗口（release）。未接管返回 -1。 */
    public native int nativeDetach();

    /** 上一帧纯色（ABGR8888 打包 int）。0 成功，负 errno 失败。 */
    public native int nativeRenderSolid(int abgr);

    /** 是否已接管窗口。1 是，0 否。 */
    public native int nativeIsAttached();
}
