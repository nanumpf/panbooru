// In-process services: network, secrets, Gelbooru source, media. No Compose.
plugins {
    alias(libs.plugins.android.library)
}

android {
    namespace = "org.panbooru.backend"
    compileSdk = 37
    defaultConfig {
        minSdk = 29
        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"
    }
    testOptions.unitTests.isIncludeAndroidResources = true
}

dependencies {
    api(project(":core"))
    api(project(":store"))
    api(libs.okhttp)
    implementation(libs.coroutines.core)
    implementation(libs.serialization.json)
    api(libs.coil.core)
    implementation(libs.androidx.exifinterface)
    testImplementation(libs.junit4)
    testImplementation(libs.okhttp.mockwebserver)
    testImplementation(libs.robolectric)
    androidTestImplementation(libs.androidx.test.runner)
    androidTestImplementation(libs.androidx.test.junit)
}
