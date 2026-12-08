// SQLite store: bundled SQLite, the shared migrations, one writer and one reader. No Compose.
plugins {
    alias(libs.plugins.android.library)
}

android {
    namespace = "org.panbooru.store"
    compileSdk = 37
    defaultConfig {
        minSdk = 29
        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"
    }
}

dependencies {
    api(libs.sqlite.bundled)
    implementation(libs.coroutines.core)
    testImplementation(libs.junit4)
    testImplementation(libs.coroutines.test)
    // Host unit tests: the Android artifact cannot load natives on the JVM, so use the JVM one.
    testImplementation(libs.sqlite.bundled.jvm)
    testImplementation(libs.sqlite.jvm)
}

// Keep the Android variants off the host test classpath: their exceptions are android.database
// stubs that lose the message, and the JVM artifacts above already provide the same classes.
configurations.matching { it.name.startsWith("test") || it.name.contains("UnitTest") }.configureEach {
    exclude(group = "androidx.sqlite", module = "sqlite-bundled")
    exclude(group = "androidx.sqlite", module = "sqlite")
}

tasks.withType<Test>().configureEach {
    // Repository's src/store directory (the Qt migrations live in migrations.cpp).
    systemProperty("qtSourceDir", rootProject.file(providers.gradleProperty("qtSourceDir").get()).absolutePath)
}
