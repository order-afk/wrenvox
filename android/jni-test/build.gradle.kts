// Tests jni.cpp and NativeEngine.kt on this computer (Linux) with the real core and the temporary voice.
// AssetManager.java and src/test/cpp stand in for Android. Run these first:
//   bench/scripts/fetch_runtimes.sh
//   python tools/prepare_piper_voice.py --out bench/out/voice-no-noise --no-noise
// Then in android/:
//   ./gradlew :jni-test:test
plugins {
    alias(libs.plugins.kotlin.jvm)
}

val repo: File = rootDir.parentFile
val native = layout.buildDirectory.dir("native").get().asFile

kotlin.sourceSets.named("main") {
    kotlin.srcDir("../app/src/main/java")
    kotlin.include("**/SpeechEngine.kt", "**/NativeEngine.kt")  // the rest of the app needs Android
}

dependencies {
    testImplementation(libs.junit)
}

val configureNative = tasks.register<Exec>("configureNative") {
    commandLine("cmake", "-S", file("src/test/cpp"), "-B", native, "-DJAVA_HOME=${System.getProperty("java.home")}")
}
val buildNative = tasks.register<Exec>("buildNative") {
    dependsOn(configureNative)
    commandLine("cmake", "--build", native, "--parallel", "--target", "wrenvox", "wvsay")
}

tasks.test {
    dependsOn(buildNative)
    outputs.upToDateWhen { false }  // Gradle does not know the voice and the libraries
    jvmArgs("-Xcheck:jni", "-Djava.library.path=$native")
    systemProperty("repo", repo)
    systemProperty("wvsay", native.resolve("core/wvsay"))
    testLogging {
        events("passed", "failed")
        exceptionFormat = org.gradle.api.tasks.testing.logging.TestExceptionFormat.FULL
    }
}
