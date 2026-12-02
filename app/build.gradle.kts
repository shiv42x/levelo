plugins {
    id("com.android.application")
}

android {
    namespace = "com.fitness.dashboard"
    compileSdk = 28

    defaultConfig {
        applicationId = "com.fitness.dashboard"
        minSdk = 24
        targetSdk = 28
        versionCode = 1
        versionName = "0.1"

        ndk {
            abiFilters += listOf("armeabi-v7a", "arm64-v8a")
        }

        externalNativeBuild {
            cmake {
                cppFlags += "-std=c++17"
            }
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = false
        }
    }

    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.22.1"
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_1_8
        targetCompatibility = JavaVersion.VERSION_1_8
    }
}
