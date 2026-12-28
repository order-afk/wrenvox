plugins {
    alias(libs.plugins.android.application) apply false
    // Only sets the Kotlin version that AGP's built-in Kotlin uses.
    alias(libs.plugins.kotlin.jvm) apply false
}
