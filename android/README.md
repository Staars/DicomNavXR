# Android-Build für Meta Quest 3

Der Forschungsprototyp zeigt ein synthetisches CT mit Volumenprojektion und drei MPR-Schnitten. Die M1-Stereo-Testszene ist per Startoption verfügbar. Das Debug-APK hat die Paket-ID `org.livernavxr.research` und verwendet `.MainActivity` als immersiven Einstieg.

## Toolchain

| Komponente | Version | Lizenz / Quelle |
| --- | --- | --- |
| OpenJDK (macOS ARM64) | 17 | GPL-2.0 mit Classpath Exception. [OpenJDK 17](https://openjdk.org/projects/jdk/17/) |
| Gradle-Distribution | 8.11.1 | Apache-2.0. [Gradle-Prüfsummen](https://gradle.org/release-checksums/) |
| Android Gradle Plugin | 8.9.2 | Apache-2.0. [Kompatibilitätstabelle](https://developer.android.com/build/releases/agp-8-9-0-release-notes) |
| Android SDK | Build Tools 35.0.0, Plattform 34, minSdk 32, targetSdk 34, compileSdk 34 | Android SDK-Lizenzvereinbarung. [Android SDK](https://developer.android.com/studio/) · [Meta-Manifest](https://developers.meta.com/vr/documentation/native/android/mobile-native-manifest/) |
| Android NDK und `glslc` | 27.0.12077973, darin enthaltener Shader-Compiler | Android SDK-Lizenzvereinbarung und jeweilige Komponentenlizenzen. Shaderc ist Apache-2.0. [NDK/Paketinstallation](https://developer.android.com/studio/projects/install-ndk) · [NDK-Shader-Compiler](https://developer.android.com/ndk/guides/graphics/shader-compilers) · [Shaderc-Lizenz](https://github.com/google/shaderc/blob/main/LICENSE) |
| Android SDK CMake | 3.22.1 | CMake BSD-3-Clause. [SDK-Paketinstallation](https://developer.android.com/studio/projects/install-ndk) · [CMake-Lizenz](https://gitlab.kitware.com/cmake/cmake/-/blob/v3.22.1/Copyright.txt) |
| OpenXR-Loader und Header | `org.khronos.openxr:openxr_loader_for_android:1.1.54`, Maven Central AAR/Prefab | Apache-2.0 oder MIT für die Loader-Quellen und API-Header. [Khronos-Release](https://github.com/KhronosGroup/OpenXR-SDK-Source/releases/tag/release-1.1.54) · [Khronos-Lizenzen](https://github.com/KhronosGroup/OpenXR-SDK/blob/release-1.1.54/COPYING.adoc) |

Die Wrapper-Skripte und die Bootstrap-JAR stammen aus der Projektvorlage von Android Studio. Die JAR ist durch die offiziell veröffentlichte Prüfsumme für Gradle 9.0.0 und 9.1.0 identifiziert (`76805e32c009c0cf0dd5d206bddc9fb22ea42e84db904b764f3047de095493f3`). Sie lädt die separat auf 8.11.1 gepinnte Distribution und prüft deren SHA-256 anhand der Wrapper-Konfiguration. Die JAR enthält ihre Apache-2.0-Lizenz. [Gradle-Prüfsummen](https://gradle.org/release-checksums/)

Den Android-SDK-Pfad bei abweichender Installation anpassen. `sdkmanager` und `apkanalyzer` stammen aus den SDK Command-Line Tools. Der offizielle macOS-ARM64-Download hat die Build-ID `15859902`. Der Build benötigt Zugriff auf Google Maven, Maven Central und die Gradle-Distribution, wenn die Pakete noch im lokalen Cache fehlen. [Android SDK-Download](https://developer.android.com/studio/) · [sdkmanager](https://developer.android.com/tools/sdkmanager)

```bash
export JAVA_HOME="$(brew --prefix openjdk@17)/libexec/openjdk.jdk/Contents/Home"
export ANDROID_HOME="$HOME/Library/Android/sdk"
export PATH="$ANDROID_HOME/cmdline-tools/latest/bin:$ANDROID_HOME/platform-tools:$PATH"
sdkmanager --sdk_root="$ANDROID_HOME" --licenses
sdkmanager --sdk_root="$ANDROID_HOME" 'platforms;android-34' 'build-tools;35.0.0' \
  'ndk;27.0.12077973' 'cmake;3.22.1' 'platform-tools'
```

Das optionale Horizon-OS-Attribut `uses-metavr-sdk` bleibt für M1 offen. Die App verwendet Android- und OpenXR-APIs, und die installierte Horizon-OS-Version wird bei der Geräteabnahme erhoben. Meta unterstützt den Khronos-Loader auf Quest 3 ab Horizon OS v62. Erweiterungen werden zur Laufzeit abgefragt. [Meta OS SDK-Versionierung](https://developers.meta.com/vr/documentation/native/android/metavr-os-sdk-versioning/) · [Meta OpenXR-Support](https://developers.meta.com/vr/documentation/native/android/mobile-openxr/)

## Debug-APK bauen und prüfen

Vom Projektstamm aus ausführen. Gradle kompiliert die GLSL-Dateien mit dem gepinnten NDK zu `assets/shaders/{stereo,phantom}.{vert,frag}.spv`. Die Runtime- und Broker-Abfragen kommen aus dem Loader-AAR. Die Prüfung arbeitet mit dem zusammengeführten Manifest aus dem APK und kontrolliert Launcher, NativeActivity-Bibliothek, Loader, ELF-ABI, Shader und das Fehlen der Internet-Berechtigung. [Khronos-Loader-Dokumentation](https://registry.khronos.org/OpenXR/specs/1.1/loader.html) · [APK Analyzer](https://developer.android.com/tools/apkanalyzer)

Die App bindet `libc++_shared.so` aus dem NDK ein. Der Khronos-Loader verwendet laut SDK-Änderungsprotokoll eine privat statisch gebundene C++-Laufzeit und meldet Prefab `stl: none`. Das tatsächliche AAR und seine Zusammenführung sind beim APK-Build zu prüfen. [Khronos-Änderungsprotokoll](https://github.com/KhronosGroup/OpenXR-SDK/blob/release-1.1.54/CHANGELOG.SDK.md) · [Android NDK C++-Laufzeiten](https://developer.android.com/ndk/guides/cpp-support)

```bash
./android/gradlew --project-dir android --no-daemon :app:assembleDebug
apk=android/app/build/outputs/apk/debug/app-debug.apk
"$ANDROID_HOME/build-tools/35.0.0/apksigner" verify --verbose "$apk"
python3 android/verify_apk.py "$apk"
```

## Quest-Tests nach Zustimmung zur Installation

```bash
adb devices -l
adb install -r android/app/build/outputs/apk/debug/app-debug.apk
adb shell am force-stop org.livernavxr.research
adb shell am start -W -a android.intent.action.MAIN \
  -c com.oculus.intent.category.VR -n org.livernavxr.research/.MainActivity
```

Für den immersiven Kaltstart zusätzlich über den Quest-App-Launcher öffnen.
Die App zeigt die Vorschau mit 128 × 128 × 250 Voxeln. Die
[Host-Referenzen](../docs/VALIDATION.md) dienen dem Sichtvergleich.
Den großen Datensatz separat und mit angeschlossenem USB-Debugging starten.

```bash
adb shell am force-stop org.livernavxr.research
adb shell am start -W -a android.intent.action.MAIN \
  -c com.oculus.intent.category.VR -n org.livernavxr.research/.MainActivity \
  --ez baseline_500mib true
adb logcat -v threadtime -s LiverNavXR:I
```

Für den Benchmark die tatsächlich gemeldete Bildwiederholrate, die
Testdauer, den Start-Thermalstatus und die Bewegungsperspektive
protokollieren. `M2 image` meldet Format, Texturgrenzen und
Speicherzuweisung. `M2 mip` dokumentiert den Traversierungspfad und die Blocktextur. `M2 frame` trennt CPU-Threadzeit, Wall-Zeit und
Vulkan-Timestamps. In der Wall-Zeit nach `xrWaitFrame` liegen auch
Synchronisationswartezeiten. `M2 compositor` meldet den tatsächlichen
Runtime-Zähler, sofern verfügbar. Geschätzte Lücken aus den
OpenXR-Anzeigezeiten sind eine separate Kennzahl. `M2 thermal` meldet
Androids Thermalstatus und Headroom, sofern verfügbar. Der große Datensatz
fordert 90 Hz an, wenn die Runtime diesen Modus anbietet. Maßgeblich ist
die gemeldete aktive Rate. Die Messungen beziehen sich auf die Debug-APK.

### M1-Regressionsmodi

Je Startoption einen eigenen Kaltstart verwenden.

```bash
adb shell am force-stop org.livernavxr.research
adb shell am start -W -a android.intent.action.MAIN \
  -c com.oculus.intent.category.VR -n org.livernavxr.research/.MainActivity \
  --ez stereo_test true --ez force_opaque true

adb shell am force-stop org.livernavxr.research
adb shell am start -W -a android.intent.action.MAIN \
  -c com.oculus.intent.category.VR -n org.livernavxr.research/.MainActivity \
  --ez stereo_test true --ez simulate_passthrough_failure true

adb logcat -d -s LiverNavXR OpenXR-Loader AndroidRuntime
```

`simulate_passthrough_failure` ruft nach 180 erfolgreichen Einreichungen mit Passthrough denselben Fehlerpfad auf wie ein entsprechendes OpenXR-Ereignis. Die Abnahme erfasst diesen Durchlauf als Fehlersimulation.

Die Abnahmekriterien und der aktuelle Teststand stehen in [ROADMAP.md](../docs/ROADMAP.md) und [STATUS.md](../docs/STATUS.md).
