// Pure Kotlin ports of src/core: no Android, no Compose.
plugins {
    alias(libs.plugins.kotlin.jvm)
}

kotlin { jvmToolchain(21) }

dependencies {
    testImplementation(libs.serialization.json)
    testImplementation(libs.junit.jupiter)
    testRuntimeOnly(libs.junit.platform.launcher)
}

tasks.test {
    useJUnitPlatform()
    systemProperty("vectorsDir", rootProject.file(providers.gradleProperty("vectorsDir").get()).absolutePath)
}
