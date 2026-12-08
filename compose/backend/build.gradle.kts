// In-process services: network, secrets, Gelbooru source, media. No Compose.
plugins {
    alias(libs.plugins.android.library)
}

android {
    namespace = "org.panbooru.backend"
    compileSdk = 37
    defaultConfig { minSdk = 29 }
}

dependencies {
    api(project(":core"))
    api(libs.okhttp)
    implementation(libs.coroutines.core)
    testImplementation(libs.junit4)
    testImplementation(libs.okhttp.mockwebserver)
}
