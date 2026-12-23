package com.munch.ohos;

import android.app.Activity;
import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.os.Bundle;
import android.util.Log;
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
        getWindow().setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));

        surfaceView = new SurfaceView(this);
        surfaceView.setZOrderOnTop(true);
        surfaceView.getHolder().setFormat(android.graphics.PixelFormat.TRANSLUCENT);
        setContentView(surfaceView);
        surfaceView.getHolder().addCallback(this);
    }

    @Override
    public void surfaceCreated(SurfaceHolder holder) {
        Surface surface = holder.getSurface();
        if (surface == null) return;
        // 仅接管窗口；此时 BufferQueue 的 buffer 可能还是初始过渡尺寸，
        // 不在 created 里填帧，等 surfaceChanged 几何稳定后再上纯色帧。
        bridge.nativeAttach(surface);
    }

    @Override
    public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
        Surface surface = holder.getSurface();
        if (surface == null) return;
        if (bridge.nativeIsAttached() != 1) {
            bridge.nativeAttach(surface);
        }
        Log.i("munch_nw", "surfaceChanged w=" + width + " h=" + height + " fmt=" + format);
        bridge.nativeRenderSolid(SOLID_ABGR);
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
