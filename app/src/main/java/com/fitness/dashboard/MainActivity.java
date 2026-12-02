package com.fitness.dashboard;

import android.app.Activity;
import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.hardware.usb.UsbDevice;
import android.hardware.usb.UsbDeviceConnection;
import android.hardware.usb.UsbManager;
import android.opengl.GLSurfaceView;
import android.os.Bundle;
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
    private static native void nativeOnSurfaceChanged(int width, int height);
    private static native void nativeOnDrawFrame();
    private static native void nativeOnTouch(int action, float x, float y);
    private static native boolean nativeInitUsb(int fd, int vid, int pid);
    private static native void nativeShutdownUsb();
    private static native void nativeSelectResistance(int level);
    private static native String nativeGetStatus();

    private GLSurfaceView glView;
    private UsbManager usbManager;
    private UsbDeviceConnection usbConnection;

    private final BroadcastReceiver usbReceiver = new BroadcastReceiver() {
        @Override
        public void onReceive(Context context, Intent intent) {
            if (ACTION_USB_PERMISSION.equals(intent.getAction())) {
                UsbDevice device = intent.getParcelableExtra(UsbManager.EXTRA_DEVICE);
                if (intent.getBooleanExtra(UsbManager.EXTRA_PERMISSION_GRANTED, false) && device != null) {
                    openUsbDevice(device);
                }
            }
        }
    };

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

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
        glView.setOnTouchListener((v, event) -> {
            nativeOnTouch(event.getActionMasked(), event.getX(), event.getY());
            return true;
        });
        setContentView(glView);

        usbManager = (UsbManager) getSystemService(Context.USB_SERVICE);
        registerReceiver(usbReceiver, new IntentFilter(ACTION_USB_PERMISSION));
        findAndRequestUsb();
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

    private void openUsbDevice(UsbDevice device) {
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
        nativeShutdownUsb();
        if (usbConnection != null) {
            usbConnection.close();
            usbConnection = null;
        }
        unregisterReceiver(usbReceiver);
        super.onDestroy();
    }
}
