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
    testImplementation(libs.coroutines.test)
    // Host unit tests: the Android artifact cannot load natives on the JVM, so use the JVM one.
    testImplementation(libs.sqlite.bundled.jvm)
    testImplementation(libs.sqlite.jvm)
    androidTestImplementation(libs.androidx.test.runner)
    androidTestImplementation(libs.androidx.test.junit)
}

// Keep the Android sqlite variants off the host test classpath (see :store); the JVM artifacts
// above provide the same classes.
configurations.matching { it.name.startsWith("test") || it.name.contains("UnitTest") }.configureEach {
    exclude(group = "androidx.sqlite", module = "sqlite-bundled")
    exclude(group = "androidx.sqlite", module = "sqlite")
}

tasks.withType<Test>().configureEach {
    // The shared test vectors of the Qt app (tests/vectors).
    systemProperty("vectorsDir", rootProject.file(providers.gradleProperty("vectorsDir").get()).absolutePath)
}
