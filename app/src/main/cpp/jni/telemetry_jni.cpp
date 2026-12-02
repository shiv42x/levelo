#include <jni.h>

#include "app/app.h"

namespace {

fitness_app::App& app() {
    static fitness_app::App instance;
    return instance;
}

}  // namespace

extern "C" {

JNIEXPORT void JNICALL
Java_com_fitness_dashboard_MainActivity_nativeOnSurfaceCreated(JNIEnv*, jclass) {
    app().onSurfaceCreated();
}

JNIEXPORT void JNICALL
Java_com_fitness_dashboard_MainActivity_nativeOnSurfaceChanged(JNIEnv*, jclass, jint width, jint height) {
    app().onSurfaceChanged(width, height);
}

JNIEXPORT void JNICALL
Java_com_fitness_dashboard_MainActivity_nativeOnDrawFrame(JNIEnv*, jclass) {
    app().onDrawFrame();
}

JNIEXPORT void JNICALL
Java_com_fitness_dashboard_MainActivity_nativeOnTouch(JNIEnv*, jclass, jint action, jfloat x, jfloat y) {
    app().onTouch(action, x, y);
}

JNIEXPORT jboolean JNICALL
Java_com_fitness_dashboard_MainActivity_nativeInitUsb(JNIEnv*, jclass, jint fd, jint vid, jint pid) {
    return app().initUsb(fd, vid, pid) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_fitness_dashboard_MainActivity_nativeShutdownUsb(JNIEnv*, jclass) {
    app().shutdownUsb();
}

JNIEXPORT void JNICALL
Java_com_fitness_dashboard_MainActivity_nativeSelectResistance(JNIEnv*, jclass, jint level) {
    app().selectResistance(level);
}

JNIEXPORT jstring JNICALL
Java_com_fitness_dashboard_MainActivity_nativeGetStatus(JNIEnv* env, jclass) {
    return env->NewStringUTF(app().statusText().c_str());
}

}  // extern "C"
