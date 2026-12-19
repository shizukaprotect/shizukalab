# Publishing ShizukaProtect on Google Play

Everything here is honest and verifiable against the code. Nothing in this guide
claims a certification, an audit, or a number the project cannot back up.

## What is already prepared in the repo

- **App bundle build.** `./gradlew :app:bundlePlayRelease` produces an AAB from
  the NDK-built, 16 KB page-aligned 64-bit libraries that Play requires. The
  build fails early with a clear message if the NDK is not installed.
- **Play vs. GitHub flavors.** The `play` flavor uses only the Storage Access
  Framework (the system file picker) and requests **no** broad-storage
  permission. The `github` flavor keeps all-files access for direct installs.
- **No internet permission.** The app has no `INTERNET` permission at all
  (`android/app/src/main/AndroidManifest.xml`), so it cannot send data anywhere.
- **Signing wired.** `keystore.properties` or the `SHIZUKA_STORE_*` environment
  variables feed the release `signingConfig`. See `keystore.properties.example`.
- **Store listing text.** `fastlane/metadata/android/{en-US,tr-TR}/` holds the
  title, short/full description and the "what's new" changelog for versionCode
  10100. These are compatible with fastlane *supply* and with the Triple-T
  Gradle Play Publisher, or you can paste them into the Play Console by hand.

## Data safety form (answers you can give truthfully)

- **Does the app collect or share user data?** No.
- **Data collected / shared:** none. There is no internet permission, no
  analytics SDK and no ad SDK.
- **Encryption in transit:** not applicable — nothing is transmitted.
- **Account required:** no.
- **Data deletion:** not applicable — no data leaves the device. Capsules and
  scripts the user creates live only in the folders the user chooses.

Target audience / content rating: a developer utility with no user-generated
public content; the questionnaire should rate it for everyone.

## What only you (the owner) can do

These steps cannot be automated — they need your accounts, a device, and a private key:

1. **Create an upload key** and keep it safe (losing it means you cannot update
   the app). For example:
   `keytool -genkeypair -v -keystore upload.jks -alias upload -keyalg RSA -keysize 4096 -validity 10000`
   Then copy `keystore.properties.example` to `keystore.properties` and fill it
   in, or set the `SHIZUKA_STORE_*` environment variables. **Never commit the
   keystore or `keystore.properties`** — both are already covered by
   `.gitignore`. Enroll in Play App Signing so Google holds the app-signing key.
2. **Register a Google Play developer account** (one-time fee) and create the
   app entry.
3. **Capture screenshots on a real device or emulator** (at least 2 phone
   screenshots, 1080×1920 or similar) and drop them in
   `fastlane/metadata/android/<locale>/images/phoneScreenshots/`, plus a 512×512
   icon and a 1024×500 feature graphic. The repo ships placeholders only.
4. **Review and submit** the data-safety form and content-rating questionnaire
   with the answers above, then roll out to a testing track first.

## Build commands

```bash
cd android
# Signed AAB for Play (needs keystore.properties or SHIZUKA_STORE_* + the NDK):
./gradlew :app:bundlePlayRelease
# Output: app/build/outputs/bundle/playRelease/app-play-release.aab

# Direct-install APK for GitHub / sideloading:
./gradlew :app:assembleGithubRelease
```

CI builds an **unsigned** APK on every `v*` tag (`.github/workflows/release-apk.yml`)
and, when the signing secrets are present, also a signed Play **AAB**
(`.github/workflows/release-aab.yml`). The AAB job is skipped automatically if
the secrets are not configured, so forks without a key still get a green build.
