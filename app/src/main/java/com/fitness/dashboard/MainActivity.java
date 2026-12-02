package com.fitness.dashboard;

import android.app.Activity;
import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.graphics.Color;
import android.hardware.usb.UsbDevice;
import android.hardware.usb.UsbDeviceConnection;
import android.hardware.usb.UsbManager;
import android.opengl.GLSurfaceView;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.Gravity;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;
import java.util.HashMap;
import javax.microedition.khronos.egl.EGLConfig;
import javax.microedition.khronos.opengles.GL10;

public class MainActivity extends Activity {
    static {
        System.loadLibrary("fitness_native");
    }

    private static final String ACTION_USB_PERMISSION = "com.fitness.dashboard.USB_PERMISSION";
    private static final int TARGET_VID = 0x213c;
    private static final int TARGET_PID = 0x0002;

    private static native void nativeOnSurfaceCreated();
    private static native void nativeOnSurfaceChanged(
        int width,
        int height
    );
    private static native void nativeOnDrawFrame();
    private static native void nativeOnTouch(
        int   action,
        float x,
        float y
    );
    private static native boolean nativeInitUsb(
        int fd,
        int vid,
        int pid
    );
    private static native void nativeShutdownUsb();
    private static native String nativeGetStatus();

    private GLSurfaceView glView;
    private UsbManager usbManager;
    private UsbDeviceConnection usbConnection;
    private TextView text;
    private final Handler uiHandler = new Handler(Looper.getMainLooper());

    private final BroadcastReceiver usbReceiver = new BroadcastReceiver() {
        @Override
        public void onReceive(
            Context context,
            Intent  intent
        ) {
            if (ACTION_USB_PERMISSION.equals(intent.getAction())) {
                UsbDevice device = intent.getParcelableExtra(UsbManager.EXTRA_DEVICE);
                if (intent.getBooleanExtra(UsbManager.EXTRA_PERMISSION_GRANTED, false) && device != null) {
                    openUsbDevice(device);
                }
            }
        }
    };

    private final Runnable uiRefreshRunnable = new Runnable() {
        @Override
        public void run() {
            if (text != null) {
                text.setText(nativeGetStatus());
            }
            uiHandler.postDelayed(this, 150);
        }
    };

    @Override
    protected void onCreate(
        Bundle savedInstanceState
    ) {
        super.onCreate(savedInstanceState);
        FrameLayout root = new FrameLayout(this);

        glView = new GLSurfaceView(this);
        glView.setEGLContextClientVersion(3);
        glView.setRenderer(new GLSurfaceView.Renderer() {
            @Override
            public void onSurfaceCreated(
                GL10      gl,
                EGLConfig config
            ) {
                nativeOnSurfaceCreated();
            }

            @Override
            public void onSurfaceChanged(
                GL10 gl,
                int  width,
                int  height
            ) {
                nativeOnSurfaceChanged(width, height);
            }

            @Override
            public void onDrawFrame(
                GL10 gl
            ) {
                nativeOnDrawFrame();
            }
        });
        root.addView(glView);

        LinearLayout overlay = new LinearLayout(this);
        overlay.setOrientation(LinearLayout.VERTICAL);
        overlay.setGravity(Gravity.START | Gravity.TOP);
        overlay.setPadding(32, 32, 32, 32);

        text = new TextView(this);
        text.setTextColor(Color.LTGRAY);
        text.setTextSize(18f);
        text.setText("Waiting for telemetry...");
        overlay.addView(text);

        root.addView(overlay);
        setContentView(root);

        glView.setOnTouchListener((v, event) -> {
            nativeOnTouch(event.getActionMasked(), event.getX(), event.getY());
            return true;
        });

        usbManager = (UsbManager) getSystemService(Context.USB_SERVICE);
        registerReceiver(usbReceiver, new IntentFilter(ACTION_USB_PERMISSION));
        findAndRequestUsb();
        uiHandler.post(uiRefreshRunnable);
    }

    private void findAndRequestUsb() {
        HashMap<String, UsbDevice> devices = usbManager.getDeviceList();
        for (UsbDevice device : devices.values()) {
            if (device.getVendorId() == TARGET_VID && device.getProductId() == TARGET_PID) {
                if (usbManager.hasPermission(device)) {
                    openUsbDevice(device);
                } else {
                    PendingIntent pi = PendingIntent.getBroadcast(this, 0, new Intent(ACTION_USB_PERMISSION), 0);
                    usbManager.requestPermission(device, pi);
                }
                return;
            }
        }
    }

    private void openUsbDevice(
        UsbDevice device
    ) {
        usbConnection = usbManager.openDevice(device);
        if (usbConnection != null) {
            nativeInitUsb(usbConnection.getFileDescriptor(), device.getVendorId(), device.getProductId());
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (glView != null) glView.onResume();
    }

    @Override
    protected void onPause() {
        super.onPause();
        if (glView != null) glView.onPause();
    }

    @Override
    protected void onDestroy() {
        uiHandler.removeCallbacks(uiRefreshRunnable);
        nativeShutdownUsb();
        if (usbConnection != null) {
            usbConnection.close();
            usbConnection = null;
        }
        unregisterReceiver(usbReceiver);
        super.onDestroy();
    }
}
