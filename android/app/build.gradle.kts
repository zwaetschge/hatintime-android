plugins { id("com.android.application") }

android {
    namespace = "ch.plum.hatintime"
    compileSdk = 35
    ndkVersion = "27.3.13750724"   // the NDK tools/build_android_so.sh uses
    buildToolsVersion = "35.0.0"
    defaultConfig {
        applicationId = "ch.plum.hatintime"
        minSdk = 29
        targetSdk = 35
        versionCode = 2
        versionName = "0.2.0"
        ndk { abiFilters += "arm64-v8a" }
        val libMain = file("src/main/jniLibs/arm64-v8a/libmain.so")
        val isLazy = System.getenv("HAT_LAZY_JIT") == "1" ||
            (System.getenv("HAT_LAZY_JIT") != "0" && libMain.exists() && libMain.length() < 30_000_000L)
        buildConfigField("boolean", "LAZY_JIT", isLazy.toString())
    }
    buildFeatures { buildConfig = true }
    // libmain.so (runtime + Clean-Room Lazy JIT or AOT lifted game code + DXVK) and libSDL3.so
    // are prebuilt with the NDK by tools/build_android_so.sh.
    packaging { jniLibs { useLegacyPackaging = true } }
    val ks = System.getenv("HAT_KEYSTORE") ?: System.getenv("HP_KEYSTORE")
    signingConfigs {
        if (ks != null) create("own") {
            storeFile = file(ks)
            storePassword = System.getenv("HAT_KEYSTORE_PASSWORD") ?: System.getenv("HP_KEYSTORE_PASSWORD")
            keyAlias = System.getenv("HAT_KEY_ALIAS") ?: System.getenv("HP_KEY_ALIAS")
            keyPassword = System.getenv("HAT_KEY_PASSWORD") ?: System.getenv("HP_KEY_PASSWORD")
        }
    }
    buildTypes {
        getByName("debug") { isDebuggable = true }
        getByName("release") {
            isMinifyEnabled = false
            signingConfig = signingConfigs.getByName(if (ks != null) "own" else "debug")
        }
    }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}
