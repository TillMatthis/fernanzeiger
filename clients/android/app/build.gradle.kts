plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

// The look and the motion live in ../../design and are shared by every client.
// The app packs them as assets under the same relative paths.
val designDir = rootProject.file("../../design")

val designAssetsDir = layout.buildDirectory.dir("generated/design-assets")

val syncDesignAssets by tasks.registering(Sync::class) {
    into(designAssetsDir)
    from(designDir.resolve("motion/assistant-motion.json"))
    from(designDir.resolve("fonts")) {
        into("fonts")
    }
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
            // Beta builds sign with the auto-generated debug keystore: installable on a
            // tablet without any secret in CI. Not for Play; replace before any wider release.
            signingConfig = signingConfigs.getByName("debug")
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

    sourceSets.getByName("main").assets.srcDir(designAssetsDir)
}

// Every task that reads the assets (merge, lint) runs after preBuild.
tasks.named("preBuild") {
    dependsOn(syncDesignAssets)
}

tasks.withType<Test>().configureEach {
    // The tests read the shared contract by path. Declare it so a change there reruns them.
    inputs.dir(designDir)
    inputs.dir(rootProject.file("../../protocol"))
    systemProperty(
        "fernanzeiger.fixtures",
        rootProject.file("../../protocol/fixtures").absolutePath,
    )
    systemProperty(
        "fernanzeiger.templates",
        rootProject.file("../../protocol/templates").absolutePath,
    )
    systemProperty(
        "fernanzeiger.motion",
        designDir.resolve("motion/assistant-motion.json").absolutePath,
    )
    systemProperty(
        "fernanzeiger.fonts",
        designDir.resolve("fonts").absolutePath,
    )
    systemProperty(
        "fernanzeiger.conformance",
        designDir.resolve("motion/conformance").absolutePath,
    )
    systemProperty(
        "fernanzeiger.rest",
        designDir.resolve("rest/conformance").absolutePath,
    )
    systemProperty(
        "fernanzeiger.widgets",
        designDir.resolve("widgets/conformance").absolutePath,
    )
    systemProperty(
        "fernanzeiger.tokens",
        designDir.resolve("tokens.json").absolutePath,
    )
    systemProperty(
        "fernanzeiger.icons",
        designDir.resolve("icons/lucide/icons.json").absolutePath,
    )
}

dependencies {
    implementation("com.squareup.okhttp3:okhttp:4.12.0")
    // Android provides org.json on device. The Maven jar is what JVM unit tests run against.
    testImplementation("org.json:json:20240303")
    testImplementation("com.squareup.okhttp3:mockwebserver:4.12.0")
    testImplementation("junit:junit:4.13.2")
}
