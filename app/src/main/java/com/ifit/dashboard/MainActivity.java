package com.ifit.dashboard;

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
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.Gravity;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;
import java.util.HashMap;
import javax.microedition.khronos.egl.EGLConfig;
import javax.microedition.khronos.opengles.GL10;

public class MainActivity extends Activity {
    static {
        System.loadLibrary("nordictrack_native");
    }

    private static final String ACTION_USB_PERMISSION = "com.ifit.dashboard.USB_PERMISSION";
    private static final int TARGET_VID = 0x213c;
    private static final int TARGET_PID = 0x0002;

    private static native void nativeOnSurfaceCreated();
    private static native void nativeOnSurfaceChanged(int width, int height);
    private static native void nativeOnDrawFrame();
    private static native boolean nativeInitUsb(int fd, int vid, int pid);
    private static native void nativeAdjustResistance(int delta);
    private static native int nativeGetResistance();
    private static native int nativeGetRpm();
    private static native String nativeGetStatus();
    private static native void nativeShutdownUsb();

    private GLSurfaceView glView;
    private UsbManager usbManager;
    private UsbDeviceConnection usbConnection;
    private TextView statusView;
    private TextView resistanceView;
    private TextView rpmView;
    private final Handler uiHandler = new Handler(Looper.getMainLooper());

    private final BroadcastReceiver usbReceiver = new BroadcastReceiver() {
        @Override
        public void onReceive(Context context, Intent intent) {
            if (ACTION_USB_PERMISSION.equals(intent.getAction())) {
                UsbDevice device = intent.getParcelableExtra(UsbManager.EXTRA_DEVICE);
                if (intent.getBooleanExtra(UsbManager.EXTRA_PERMISSION_GRANTED, false) && device != null) {
                    openUsbDevice(device);
                } else {
                    statusView.setText("USB permission denied");
                }
            }
        }
    };

    private final Runnable uiRefreshRunnable = new Runnable() {
        @Override
        public void run() {
            resistanceView.setText("RES: " + nativeGetResistance());
            rpmView.setText("RPM: " + nativeGetRpm());
            statusView.setText(nativeGetStatus());
            uiHandler.postDelayed(this, 150);
        }
    };

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        FrameLayout root = new FrameLayout(this);

        glView = new GLSurfaceView(this);
        glView.setEGLContextClientVersion(3);
        glView.setRenderer(new GLSurfaceView.Renderer() {
            @Override
            public void onSurfaceCreated(GL10 gl, EGLConfig config) {
                nativeOnSurfaceCreated();
            }

            @Override
            public void onSurfaceChanged(GL10 gl, int width, int height) {
                nativeOnSurfaceChanged(width, height);
            }

            @Override
            public void onDrawFrame(GL10 gl) {
                nativeOnDrawFrame();
            }
        });
        root.addView(glView);

        LinearLayout overlay = new LinearLayout(this);
        overlay.setOrientation(LinearLayout.VERTICAL);
        overlay.setGravity(Gravity.CENTER_HORIZONTAL);
        overlay.setPadding(32, 32, 32, 32);

        statusView = new TextView(this);
        statusView.setTextColor(Color.LTGRAY);
        statusView.setTextSize(16f);
        statusView.setText("Initializing USB...");
        overlay.addView(statusView);

        LinearLayout metricsRow = new LinearLayout(this);
        metricsRow.setOrientation(LinearLayout.HORIZONTAL);
        metricsRow.setGravity(Gravity.CENTER);
        metricsRow.setPadding(0, 24, 0, 24);

        resistanceView = new TextView(this);
        resistanceView.setTextColor(Color.WHITE);
        resistanceView.setTextSize(42f);
        resistanceView.setPadding(32, 0, 32, 0);
        resistanceView.setText("RES: --");

        rpmView = new TextView(this);
        rpmView.setTextColor(Color.CYAN);
        rpmView.setTextSize(42f);
        rpmView.setPadding(32, 0, 32, 0);
        rpmView.setText("RPM: --");

        metricsRow.addView(resistanceView);
        metricsRow.addView(rpmView);
        overlay.addView(metricsRow);

        LinearLayout buttonsRow = new LinearLayout(this);
        buttonsRow.setOrientation(LinearLayout.HORIZONTAL);
        buttonsRow.setGravity(Gravity.CENTER);

        Button decBtn = new Button(this);
        decBtn.setText("  -1 RES  ");
        decBtn.setTextSize(24f);
        decBtn.setOnClickListener(v -> nativeAdjustResistance(-1));

        Button incBtn = new Button(this);
        incBtn.setText("  +1 RES  ");
        incBtn.setTextSize(24f);
        incBtn.setOnClickListener(v -> nativeAdjustResistance(1));

        buttonsRow.addView(decBtn);
        buttonsRow.addView(incBtn);
        overlay.addView(buttonsRow);

        root.addView(overlay);
        setContentView(root);

        usbManager = (UsbManager) getSystemService(Context.USB_SERVICE);
        IntentFilter filter = new IntentFilter(ACTION_USB_PERMISSION);
        registerReceiver(usbReceiver, filter);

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
                    statusView.setText("Requesting USB permission...");
                }
                return;
            }
        }
        statusView.setText("BrainBoard (213c:0002) not found");
    }

    private void openUsbDevice(UsbDevice device) {
        usbConnection = usbManager.openDevice(device);
        if (usbConnection == null) {
            statusView.setText("openDevice() returned null");
            return;
        }
        nativeInitUsb(usbConnection.getFileDescriptor(), device.getVendorId(), device.getProductId());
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
