import java.util.Properties

plugins {
  alias(libs.plugins.android.application)
}

// ─── Native engine source selection ──────────────────────────────────────────
// 1) NDK installed: libshizuka.so is built from the project's engine CMake for 4 ABIs,
//    16 KB page aligned (the path REQUIRED for Google Play). This is the default for CI/desktop.
// 2) build-on-phone.sh was run: libshizuka.so under src/main/jniLibs/arm64-v8a (on-device build).
// There is only ONE native library now (no separate executable), so the wiring is simple.
val allAbis = listOf("arm64-v8a", "armeabi-v7a", "x86_64", "x86")
val ndkVersionName: String = libs.versions.ndk.get()

val localProps = Properties().apply {
  rootProject.file("local.properties").takeIf { it.isFile }?.inputStream()?.use { load(it) }
}
val sdkPath: String? = localProps.getProperty("sdk.dir")
    ?: System.getenv("ANDROID_HOME")
    ?: System.getenv("ANDROID_SDK_ROOT")
val ndkFound = (sdkPath != null && File(sdkPath, "ndk/$ndkVersionName").isDirectory) ||
    System.getenv("ANDROID_NDK_HOME") != null
val phoneLibs = file("src/main/jniLibs/arm64-v8a/libshizuka.so").isFile
val useNdk = ndkFound && !phoneLibs
val abis = if (useNdk) allAbis else listOf("arm64-v8a")
logger.lifecycle(
    "ShizukaProtect engine: " + when {
      useNdk -> "built from source with NDK $ndkVersionName (${allAbis.joinToString()})"
      phoneLibs -> "built on-device (src/main/jniLibs/arm64-v8a)"
      else -> "NONE found — install the NDK, or run build-on-phone.sh first"
    })

// ─── Signing ──────────────────────────────────────────────────────────────────
// keystore.properties (see keystore.properties.example) or environment variables:
// SHIZUKA_STORE_FILE, SHIZUKA_STORE_PASSWORD, SHIZUKA_KEY_ALIAS, SHIZUKA_KEY_PASSWORD
val keystoreProps = Properties().apply {
  rootProject.file("keystore.properties").takeIf { it.isFile }?.inputStream()?.use { load(it) }
}
fun signingValue(key: String, env: String): String? =
    keystoreProps.getProperty(key) ?: System.getenv(env)
val uploadStoreFile = signingValue("storeFile", "SHIZUKA_STORE_FILE")
val hasUploadKey = uploadStoreFile != null && rootProject.file(uploadStoreFile).isFile
val allowDebugSigning = providers.gradleProperty("shizuka.allowDebugSigning").orNull == "true"
// On-device (AndroidIDE) aapt2 cannot read the newest platform android.jar: build-on-phone.sh
// passes -Pshizuka.compileSdk=34. targetSdk may not exceed the compile SDK.
val compileSdkOverride = providers.gradleProperty("shizuka.compileSdk").orNull?.toIntOrNull()
val compileSdkLevel = compileSdkOverride ?: libs.versions.compileSdk.get().toInt()
val targetSdkLevel = minOf(libs.versions.targetSdk.get().toInt(), compileSdkLevel)

android {
  namespace = "io.shizukaprotect.studio"
  compileSdk = compileSdkLevel
  ndkVersion = ndkVersionName

  defaultConfig {
    applicationId = "io.shizukaprotect"
    minSdk = libs.versions.minSdk.get().toInt()
    targetSdk = targetSdkLevel
    versionCode = 11001
    versionName = "1.10.1"
    ndk {
      abiFilters += abis
    }
    if (useNdk) {
      externalNativeBuild {
        cmake {
          arguments += listOf("-DANDROID_STL=c++_static", "-DCMAKE_BUILD_TYPE=Release")
          // Only the JNI shared library (libshizuka.so) and its static deps are needed.
          targets += "shizuka_jni"
        }
      }
    }
  }

  if (useNdk) {
    externalNativeBuild {
      cmake {
        // The engine's own top-level CMake already produces libshizuka.so (with the JNI entry
        // point and 16 KB page alignment) when configured for Android.
        path = file("../../CMakeLists.txt")
        version = libs.versions.cmake.get()
      }
    }
  }

  flavorDimensions += "distribution"
  productFlavors {
    // Google Play: Storage Access Framework (SAF) only, NO "all files access" permission.
    create("play") {
      dimension = "distribution"
      buildConfigField("boolean", "ALL_FILES_ACCESS", "false")
    }
    // GitHub / direct install: broad storage access for editing files in place.
    create("github") {
      dimension = "distribution"
      versionNameSuffix = "-github"
      buildConfigField("boolean", "ALL_FILES_ACCESS", "true")
    }
  }

  signingConfigs {
    if (hasUploadKey) {
      create("upload") {
        storeFile = rootProject.file(uploadStoreFile!!)
        storePassword = signingValue("storePassword", "SHIZUKA_STORE_PASSWORD")
        keyAlias = signingValue("keyAlias", "SHIZUKA_KEY_ALIAS")
        keyPassword = signingValue("keyPassword", "SHIZUKA_KEY_PASSWORD")
      }
    }
  }

  buildTypes {
    release {
      isMinifyEnabled = true
      isShrinkResources = true
      proguardFiles(
          getDefaultProguardFile("proguard-android-optimize.txt"), "proguard-rules.pro")
      signingConfig = when {
        hasUploadKey -> signingConfigs.getByName("upload")
        allowDebugSigning -> signingConfigs.getByName("debug")
        else -> null
      }
    }
    debug {
      applicationIdSuffix = ".debug"
      versionNameSuffix = "-debug"
    }
  }

  buildFeatures {
    buildConfig = true
  }

  sourceSets {
    getByName("main") {
      // With the NDK path, externalNativeBuild packages libshizuka.so automatically.
      // The on-device path provides it under src/main/jniLibs.
      if (!useNdk) {
        jniLibs.setSrcDirs(listOf("src/main/jniLibs"))
      }
    }
  }

  compileOptions {
    sourceCompatibility = JavaVersion.VERSION_17
    targetCompatibility = JavaVersion.VERSION_17
  }

  lint {
    lintConfig = file("lint.xml")
    abortOnError = true
    checkReleaseBuilds = true
    warningsAsErrors = false
  }
}

tasks.withType<JavaCompile>().configureEach {
  options.encoding = "UTF-8"
  options.compilerArgs.addAll(listOf("-Xlint:all", "-Xlint:-options"))
}

// The Play release may only be produced from source-built, 16 KB aligned 64-bit libraries.
tasks.configureEach {
  if (name.startsWith("bundlePlay") || name.startsWith("assemblePlayRelease")) {
    doFirst {
      if (!useNdk) {
        throw GradleException(
            "The Play build must be compiled with the NDK $ndkVersionName (16 KB page alignment). " +
                "Install the NDK from SDK Manager or use CI.")
      }
    }
  }
}

// On-device convenience: after a github-debug build (e.g. the AndroidIDE Build/Run button),
// copy the APK to the phone's shared Download folder so it is easy to find and install.
// This mirrors what build-on-phone.sh does. It never fails the build: if the Download folder
// is not available or not writable, it just logs and leaves the APK in build/outputs.
val exportGithubDebugApk = tasks.register("exportGithubDebugApkToDownload") {
  description = "Copy the github-debug APK to /storage/emulated/0/Download/ShizukaProtect.apk."
  doLast {
    val apk = layout.buildDirectory.file("outputs/apk/github/debug/app-github-debug.apk").get().asFile
    val downloadDir = File("/storage/emulated/0/Download")
    try {
      when {
        !apk.isFile -> logger.lifecycle("exportApk: APK not found at ${apk.path} — skipped")
        !downloadDir.isDirectory -> logger.lifecycle("exportApk: ${downloadDir.path} not available — skipped")
        else -> {
          val dest = File(downloadDir, "ShizukaProtect.apk")
          apk.copyTo(dest, overwrite = true)
          logger.lifecycle("exportApk: copied APK -> ${dest.path}")
        }
      }
    } catch (e: Exception) {
      logger.warn("exportApk: could not copy APK to Download (${e.message}); APK is still at ${apk.path}")
    }
  }
}
tasks.matching { it.name == "assembleGithubDebug" }.configureEach {
  finalizedBy(exportGithubDebugApk)
}
