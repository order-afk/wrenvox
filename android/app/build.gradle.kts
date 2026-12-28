// The Wrenvox app. Run bench/scripts/fetch_runtimes.sh first, then in android/:
//   ./gradlew assembleDebug
// writes one APK for each ABI into app/build/outputs/apk/debug. scripts/check_apk.sh checks them.
//   ./gradlew testDebugUnitTest
// runs the tests in src/test on this computer. They need no voice.
//   ./gradlew connectedDebugAndroidTest
// runs the tests in src/androidTest on a connected device and then removes the app, and its voice folder with it.
// EngineContractTest.kt says which voice they need.
plugins {
    alias(libs.plugins.android.application)
}

val repo: File = rootDir.parentFile
val runtimes = repo.resolve("bench/third_party/runtimes")

android {
    namespace = "app.wrenvox"
    compileSdk {
        version = release(37) {
            minorApiLevel = 1
        }
    }
    ndkVersion = "29.0.14206865"

    defaultConfig {
        applicationId = "app.wrenvox"
        minSdk = 24
        targetSdk = 36
        versionCode = 1
        versionName = "0.1"
        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"

        externalNativeBuild {
            cmake {
                targets += "wrenvox"  // and not the command-line tools of the core and the frontend
            }
        }
    }

    buildTypes {
        debug {
            applicationIdSuffix = ".debug"
            externalNativeBuild {
                cmake {
                    // Optimized like a release build: the T8 is measured with the debug APK.
                    arguments += "-DCMAKE_BUILD_TYPE=RelWithDebInfo"
                }
            }
        }
    }

    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.31.5"
        }
    }

    splits {
        abi {
            isEnable = true
            reset()
            include("armeabi-v7a", "arm64-v8a", "x86", "x86_64")
            isUniversalApk = false
        }
    }

    sourceSets.named("main") {
        assets.directories += repo.resolve("frontend/data").path
        jniLibs.directories += runtimes.resolve("onnxruntime-android/jni").path
    }

    packaging {
        jniLibs {
            excludes += "**/libonnxruntime4j_jni.so"  // the Java binding: the core uses the C++ interface
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    testOptions {
        unitTests {
            isReturnDefaultValues = true  // for android.util.Log, which throws otherwise
        }
    }
}

dependencies {
    testImplementation(libs.junit)
    androidTestImplementation(libs.androidx.test.core)
    androidTestImplementation(libs.androidx.test.runner)
}

val checkRuntimes = tasks.register("checkRuntimes") {
    val lastPackage = runtimes.resolve("doctest/doctest.h")  // of the script
    doLast {
        if (!lastPackage.exists()) {
            throw GradleException("The runtimes are missing. Run bench/scripts/fetch_runtimes.sh first.")
        }
    }
}
tasks.named("preBuild") {
    dependsOn(checkRuntimes)
}
