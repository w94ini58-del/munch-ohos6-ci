package com.munch.ohos;

import android.app.Activity;
import android.os.Bundle;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.WindowManager;

/**
 * MainActivity —— 最小宿主壳：占满屏幕的 SurfaceView，把 Surface 交给 native 窗口层。
 *
 * 首期目标（#43 最小上屏闭环）：Surface 创建后 nativeAttach，上一帧纯色验证宿主
 * composer 能合成出屏；后续再接 OH 帧泵 / 触摸回灌。
 */
public class MainActivity extends Activity implements SurfaceHolder.Callback {

    private final NwBridge bridge = new NwBridge();
    private SurfaceView surfaceView;

    /* ABGR8888 纯色帧：默认红 0x00FF0000。联调时可换色确认刷新。 */
    private static final int SOLID_ABGR = 0x00FF0000;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);

        surfaceView = new SurfaceView(this);
        setContentView(surfaceView);
        surfaceView.getHolder().addCallback(this);
    }

    @Override
    public void surfaceCreated(SurfaceHolder holder) {
        Surface surface = holder.getSurface();
        if (surface == null) return;
        int rc = bridge.nativeAttach(surface);
        if (rc == 0) {
            bridge.nativeRenderSolid(SOLID_ABGR);
        }
    }

    @Override
    public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
        /* 几何变化后重绘一帧纯色；帧泵接入后替换为桥队列帧。 */
        if (bridge.nativeIsAttached() == 1) {
            bridge.nativeRenderSolid(SOLID_ABGR);
        }
    }

    @Override
    public void surfaceDestroyed(SurfaceHolder holder) {
        bridge.nativeDetach();
    }

    @Override
    protected void onDestroy() {
        bridge.nativeDetach();
        super.onDestroy();
    }
}
