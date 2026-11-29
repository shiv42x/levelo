package com.ifit.dashboard;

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
    // Runs once when MainActivity class is loaded; loads libnordictrack_native.so from the APK.
    static {
        System.loadLibrary("nordictrack_native");
    }

    // Unique broadcast action name so we know when the user answers Android's USB permission dialog.
    private static final String ACTION_USB_PERMISSION = "com.ifit.dashboard.USB_PERMISSION";

    // Hardware IDs for the NordicTrack BrainBoard.
    private static final int TARGET_VID = 0x213c;
    private static final int TARGET_PID = 0x0002;

    // `native` means "no Java body here — look for this function in C++ via JNI".
    private static native void nativeOnSurfaceCreated();
    private static native void nativeOnSurfaceChanged(int width, int height);
    private static native void nativeOnDrawFrame();
    private static native void nativeOnTouch(int action, float x, float y);
    private static native boolean nativeInitUsb(int fd, int vid, int pid);
    private static native void nativeShutdownUsb();

    private GLSurfaceView glView;
    private UsbManager usbManager;
    // Must stay referenced in Java; if closed/GC'd, Android closes the underlying file descriptor.
    private UsbDeviceConnection usbConnection;

    // Callback invoked by Android when the user taps Allow/Deny on the USB permission popup.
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
        glView.setEGLContextClientVersion(3);  // Request an OpenGL ES 3.x context.
        glView.setRenderer(new GLSurfaceView.Renderer() {
            @Override
            public void onSurfaceCreated(GL10 gl, EGLConfig config) {
                nativeOnSurfaceCreated();  // Runs once on the GL thread when the surface is ready.
            }

            @Override
            public void onSurfaceChanged(GL10 gl, int width, int height) {
                nativeOnSurfaceChanged(width, height);  // Runs on startup and any screen resize.
            }

            @Override
            public void onDrawFrame(GL10 gl) {
                nativeOnDrawFrame();  // Runs ~60 times/sec on the GL thread.
            }
        });
        // Forward touch events (action = DOWN/MOVE/UP, x/y in screen pixels) to C++.
        glView.setOnTouchListener((v, event) -> {
            nativeOnTouch(event.getActionMasked(), event.getX(), event.getY());
            return true;  // true = we consumed the touch event.
        });
        setContentView(glView);  // Make glView fill the entire screen.

        usbManager = (UsbManager) getSystemService(Context.USB_SERVICE);
        // Listen for our custom USB permission broadcast.
        registerReceiver(usbReceiver, new IntentFilter(ACTION_USB_PERMISSION));
        findAndRequestUsb();
    }

    private void findAndRequestUsb() {
        HashMap<String, UsbDevice> devices = usbManager.getDeviceList();
        for (UsbDevice device : devices.values()) {
            if (device.getVendorId() == TARGET_VID && device.getProductId() == TARGET_PID) {
                if (usbManager.hasPermission(device)) {
                    openUsbDevice(device);  // Already permitted -> open immediately.
                } else {
                    // PendingIntent lets Android send the ACTION_USB_PERMISSION broadcast back to us.
                    PendingIntent pi = PendingIntent.getBroadcast(this, 0, new Intent(ACTION_USB_PERMISSION), 0);
                    usbManager.requestPermission(device, pi);
                }
                return;
            }
        }
    }

    private void openUsbDevice(UsbDevice device) {
        usbConnection = usbManager.openDevice(device);  // Opens the USB device and returns a handle.
        if (usbConnection != null) {
            // getFileDescriptor() returns the integer Linux fd that libusb_wrap_sys_device() needs.
            nativeInitUsb(usbConnection.getFileDescriptor(), device.getVendorId(), device.getProductId());
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (glView != null) glView.onResume();  // Resume GL render thread when app comes to foreground.
    }

    @Override
    protected void onPause() {
        super.onPause();
        if (glView != null) glView.onPause();  // Pause GL render thread when app goes to background.
    }

    @Override
    protected void onDestroy() {
        nativeShutdownUsb();  // Stop C++ polling thread BEFORE closing the Java USB connection.
        if (usbConnection != null) {
            usbConnection.close();
            usbConnection = null;
        }
        unregisterReceiver(usbReceiver);
        super.onDestroy();
    }
}
