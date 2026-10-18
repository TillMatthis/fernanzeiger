plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

android {
    namespace = "de.tillmaessen.fernanzeiger"
    compileSdk = 35
    buildToolsVersion = "34.0.0"

    defaultConfig {
        applicationId = "de.tillmaessen.fernanzeiger"
        minSdk = 23
        targetSdk = 35
        versionCode = 1
        versionName = "0.1.0"
    }

    buildTypes {
        release {
            isMinifyEnabled = false
        }
    }

    compileOptions {
        // Gradle runs on JDK 21. Bytecode stays on 17 so D8 can emit DEX for API 23.
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    kotlinOptions {
        jvmTarget = "17"
    }
}

tasks.withType<Test>().configureEach {
    systemProperty(
        "fernanzeiger.fixtures",
        rootProject.file("../protocol/fixtures").absolutePath,
    )
    systemProperty(
        "fernanzeiger.templates",
        rootProject.file("../protocol/templates").absolutePath,
    )
    systemProperty(
        "fernanzeiger.motion",
        rootProject.file("app/src/main/assets/assistant-motion.json").absolutePath,
    )
    systemProperty(
        "fernanzeiger.fonts",
        rootProject.file("app/src/main/assets/fonts").absolutePath,
    )
}

dependencies {
    implementation("com.squareup.okhttp3:okhttp:4.12.0")
    // Android provides org.json on device. The Maven jar is what JVM unit tests run against.
    testImplementation("org.json:json:20240303")
    testImplementation("com.squareup.okhttp3:mockwebserver:4.12.0")
    testImplementation("junit:junit:4.13.2")
}
