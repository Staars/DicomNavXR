# Android-Build für Meta Quest 3

Der Forschungsprototyp zeigt lokal ausgewählte DICOM-Serien als zentriertes 3D-Volumen. Die M1-Stereo-Testszene ist per Startoption verfügbar. Das Debug-APK hat die Paket-ID `org.livernavxr.research` und verwendet `.MainActivity` als immersiven Einstieg.

## Toolchain

| Komponente | Version | Lizenz / Quelle |
| --- | --- | --- |
| OpenJDK (macOS ARM64) | 17 | GPL-2.0 mit Classpath Exception. [OpenJDK 17](https://openjdk.org/projects/jdk/17/) |
| Gradle-Distribution | 9.3.1 | Apache-2.0. [Gradle-Prüfsummen](https://gradle.org/release-checksums/) |
| Android Gradle Plugin | 9.1.1 | Apache-2.0. [Kompatibilitätstabelle](https://developer.android.com/build/releases/agp-9-1-0-release-notes) |
| Android SDK | Build Tools 36.0.0, Plattform 37.0, minSdk 32, targetSdk 34, compileSdk 37 | Android SDK-Lizenzvereinbarung. [Android SDK](https://developer.android.com/studio/) · [Meta-Manifest](https://developers.meta.com/vr/documentation/native/android/mobile-native-manifest/) |
| Android NDK und `glslc` | 27.0.12077973, darin enthaltener Shader-Compiler | Android SDK-Lizenzvereinbarung und jeweilige Komponentenlizenzen. Shaderc ist Apache-2.0. [NDK/Paketinstallation](https://developer.android.com/studio/projects/install-ndk) · [NDK-Shader-Compiler](https://developer.android.com/ndk/guides/graphics/shader-compilers) · [Shaderc-Lizenz](https://github.com/google/shaderc/blob/main/LICENSE) |
| Android SDK CMake | 3.22.1 | CMake BSD-3-Clause. [SDK-Paketinstallation](https://developer.android.com/studio/projects/install-ndk) · [CMake-Lizenz](https://gitlab.kitware.com/cmake/cmake/-/blob/v3.22.1/Copyright.txt) |
| OpenXR-Loader und Header | `org.khronos.openxr:openxr_loader_for_android:1.1.54`, Maven Central AAR/Prefab | Apache-2.0 oder MIT für die Loader-Quellen und API-Header. [Khronos-Release](https://github.com/KhronosGroup/OpenXR-SDK-Source/releases/tag/release-1.1.54) · [Khronos-Lizenzen](https://github.com/KhronosGroup/OpenXR-SDK/blob/release-1.1.54/COPYING.adoc) |

Die Wrapper-Skripte und die Bootstrap-JAR stammen aus der Projektvorlage von Android Studio. Die JAR ist durch die offiziell veröffentlichte Prüfsumme für Gradle 9.0.0 und 9.1.0 identifiziert (`76805e32c009c0cf0dd5d206bddc9fb22ea42e84db904b764f3047de095493f3`). Sie lädt die separat auf 9.3.1 gepinnte Distribution und prüft deren SHA-256 anhand der Wrapper-Konfiguration. Die JAR enthält ihre Apache-2.0-Lizenz. [Gradle-Prüfsummen](https://gradle.org/release-checksums/)

Den Android-SDK-Pfad bei abweichender Installation anpassen. `sdkmanager` und `apkanalyzer` stammen aus den SDK Command-Line Tools. Der offizielle macOS-ARM64-Download hat die Build-ID `15859902`. Der Build benötigt Zugriff auf Google Maven, Maven Central und die Gradle-Distribution, wenn die Pakete noch im lokalen Cache fehlen. [Android SDK-Download](https://developer.android.com/studio/) · [sdkmanager](https://developer.android.com/tools/sdkmanager)

```bash
export JAVA_HOME="$(brew --prefix openjdk@17)/libexec/openjdk.jdk/Contents/Home"
export ANDROID_HOME="$HOME/Library/Android/sdk"
export PATH="$ANDROID_HOME/cmdline-tools/latest/bin:$ANDROID_HOME/platform-tools:$PATH"
sdkmanager --sdk_root="$ANDROID_HOME" --licenses
sdkmanager --sdk_root="$ANDROID_HOME" 'platforms;android-37.0' 'build-tools;36.0.0' \
  'ndk;27.0.12077973' 'cmake;3.22.1' 'platform-tools'
```

Den Eintrag `glslc.dir` in `android/local.properties` auf das Shader-Tool-Verzeichnis des gepinnten NDK setzen. Auf macOS heißt das Verzeichnis auch auf ARM64 `darwin-x86_64`. Der Wert ist ein absoluter Pfad, zum Beispiel `/Users/name/Library/Android/sdk/ndk/27.0.12077973/shader-tools/darwin-x86_64`. [Shader-Konfiguration ab AGP 9](https://developer.android.com/build/releases/agp-9-0-0-release-notes)

Das optionale Horizon-OS-Attribut `uses-metavr-sdk` bleibt für M1 offen. Die App verwendet Android- und OpenXR-APIs, und die installierte Horizon-OS-Version wird bei der Geräteabnahme erhoben. Meta unterstützt den Khronos-Loader auf Quest 3 ab Horizon OS v62. Erweiterungen werden zur Laufzeit abgefragt. [Meta OS SDK-Versionierung](https://developers.meta.com/vr/documentation/native/android/metavr-os-sdk-versioning/) · [Meta OpenXR-Support](https://developers.meta.com/vr/documentation/native/android/mobile-openxr/)

## Debug-APK bauen und prüfen

Vom Projektstamm aus ausführen. Gradle kompiliert die GLSL-Dateien mit dem gepinnten NDK zu `assets/shaders/{stereo,phantom}.{vert,frag}.spv`. Das App-Manifest führt die Broker-Authorities des Loader-AAR mit der Authority des lokalen Dokumentproviders zusammen. Die Dienstabfragen übernimmt es aus dem AAR. Die APK-Prüfung kontrolliert Launcher, NativeActivity-Bibliothek, Loader, ELF-ABI, Shader, OpenXR- und Dateidialog-Abfragen sowie das Fehlen der Internetberechtigung. [Khronos-Loader-Dokumentation](https://registry.khronos.org/OpenXR/specs/1.1/loader.html) · [Android-Paketsichtbarkeit](https://developer.android.com/training/package-visibility/declaring) · [APK Analyzer](https://developer.android.com/tools/apkanalyzer)

Die App bindet `libc++_shared.so` aus dem NDK ein. Der Khronos-Loader verwendet laut SDK-Änderungsprotokoll eine privat statisch gebundene C++-Laufzeit und meldet Prefab `stl: none`. Das tatsächliche AAR und seine Zusammenführung sind beim APK-Build zu prüfen. [Khronos-Änderungsprotokoll](https://github.com/KhronosGroup/OpenXR-SDK/blob/release-1.1.54/CHANGELOG.SDK.md) · [Android NDK C++-Laufzeiten](https://developer.android.com/ndk/guides/cpp-support)

```bash
./android/gradlew --project-dir android --no-daemon :app:assembleDebug
apk=android/app/build/outputs/apk/debug/app-debug.apk
"$ANDROID_HOME/build-tools/36.0.0/apksigner" verify --verbose "$apk"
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
Die App zeigt **NO DICOM LOADED** und **PRESS A TO LOAD DICOM**.
**A** am rechten Touch-Controller öffnet die lokale Ordnerauswahl.
Die [Host-Referenzen und synthetischen Serien](../docs/VALIDATION.md)
dienen dem Sichtvergleich und den Leistungstests.

### HUD und automatischer Ruhezustand

Ein Druck auf den **rechten Daumenstick** blendet das HUD aus. Ein
erneuter Druck blendet es wieder ein. Ausgeblendet sind Statusanzeige,
Richtungspfeil, Schaltflächen, HU-Beschriftung und Zeigestrahlen. Die
ausgeblendeten Schaltflächen sind inaktiv. CT, Liege, VOI-Rahmen und
direkte Controller-Bedienung bleiben verfügbar. [Touch-Controller in OpenXR](https://registry.khronos.org/OpenXR/specs/1.0-khr/html/xrspec.html#_oculus_touch_controller_profile) · [Touch Plus](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XR_META_touch_controller_plus.html)

Die Quest 3 verwendet die in Horizon OS unter **Einstellungen → Energie →
Automatischer Ruhezustand** gewählte Wartezeit nach dem Absetzen. Meldet
die OpenXR-Laufzeit das Absetzen über `XR_EXT_user_presence`, setzt der
Viewer Eingabe und Bildausgabe bereits bis zum Wiederaufsetzen aus.
Der Viewer folgt auch dem Pausen- und Fortsetzungszustand von Android
und OpenXR. [Meta Quest-Ruhezustand](https://developers.meta.com/vr/resources/vrc-quest-functional-2/) · [OpenXR-Anwesenheitsereignis](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrEventDataUserPresenceChangedEXT.html)

Für den Quest-Test mit einer synthetischen Serie das HUD aus- und wieder
einblenden, dabei auch die VOI-Bedienung und die Reaktion auf die
ausgeblendeten Schaltflächen prüfen. Anschließend die Quest länger als
die eingestellte Wartezeit absetzen und nach dem Aufsetzen prüfen, ob
CT, Ansicht und HUD-Zustand erhalten sind.

Für den Benchmark die tatsächlich gemeldete Bildwiederholrate, die
Testdauer, den Start-Thermalstatus und die Bewegungsperspektive
protokollieren. `DICOM image` meldet Format, Texturgrenzen und
Speicherzuweisung. `DICOM mip` dokumentiert den Traversierungspfad und die Blocktextur. `M2 frame` trennt CPU-Threadzeit, Wall-Zeit und
Vulkan-Timestamps. In der Wall-Zeit nach `xrWaitFrame` liegen auch
Synchronisationswartezeiten. `M2 compositor` meldet den tatsächlichen
Runtime-Zähler, sofern verfügbar. Geschätzte Lücken aus den
OpenXR-Anzeigezeiten sind eine separate Kennzahl. `M2 thermal` meldet
Androids Thermalstatus und Headroom, sofern verfügbar. Die Anzeige läuft
mit der aktiven Bildwiederholrate der Runtime. Die Messungen beziehen sich
auf die Debug-APK.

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

## M3 · DICOM-Build und Quest-Test

Der reguläre Android-Build aktiviert den DICOM-Import. CMake bezieht das
offizielle DCMTK-Archiv 3.7.0 mit SHA-256-Prüfung. Die Einbindung verwendet
`ofstd`, `oflog`, `dcmdata` und dessen Link-Abhängigkeit `oficonv` mit eingebautem Wörterbuch. Zeichensatzkonvertierung bleibt deaktiviert. Für Details zu
den BSD-artigen und komponentenspezifischen Lizenzen gilt der vollständige
Upstream-Hinweis `COPYRIGHT`. CMake kopiert ihn in das
native Build-Verzeichnis. [DCMTK 3.7.0](https://github.com/DCMTK/dcmtk/releases/tag/DCMTK-3.7.0) · [DCMTK COPYRIGHT](https://github.com/DCMTK/dcmtk/blob/DCMTK-3.7.0/COPYRIGHT)

Für einen Offline-Build kann ein bereits heruntergeladenes,
unverändertes Archiv angegeben werden:

```bash
./android/gradlew --project-dir android --offline --no-daemon \
  -PdcmtkArchive=/absoluter/pfad/dcmtk-3.7.0.tar.gz :app:assembleDebug
```

Die erwartete SHA-256 lautet
`4158ecde05904b075204db1ce07b0f82922dd62ab79586a5ad50cea22e92be08`.
Der Import muss für einen Regressionstest ohne bereitgestelltes Archiv
explizit deaktiviert werden. `-PwithDicom=false` erzeugt die Variante
`0.3.0-nodicom`. Sie zeigt **DICOM IMPORT DISABLED** und unterstützt die
expliziten M1-Regressionsmodi.

### Lokale synthetische Serien

Fixtures nach dem [Abnahmeprotokoll](../docs/VALIDATION.md) erzeugen.
Nach Installationsfreigabe die Testordner über USB nach
`/sdcard/Documents/LiverNavXR/` kopieren:

```bash
adb shell mkdir -p /sdcard/Documents/LiverNavXR
adb push build/m3-fixtures/regular /sdcard/Documents/LiverNavXR/
adb push build/m3-fixtures/irregular /sdcard/Documents/LiverNavXR/
```

Im Headset öffnet **A** am rechten Touch-Controller die lokale
Ordnerauswahl. Dort einen Unterordner mit genau einer Serie wählen.
Bei einem Start mit `load_staged_hybrid=true` lädt **A** stattdessen das
vorbereitete Hybridpaket erneut. Der Importpfad akzeptiert lokale
Ordner des geprüften Systemproviders.
Cloudquellen und weitere Provider werden vor dem Dateizugriff abgelehnt.
Direkte Dateien werden vorübergehend in den privaten Cache kopiert.
Der Import ist auf 4096 Dateien und 768 MiB Quelldaten pro Ordner begrenzt.
Diese Werte sind technische Ressourcenlimits.

Unterstützt werden klassische unkomprimierte CT-Einzelbilder mit
`MONOCHROME2`, 16 Bit Speicherwort und linearer HU-Umrechnung.
Ein Ordner muss ein reguläres orthogonales Raster aus derselben
Serie und demselben Referenzrahmen bilden. Komprimierte Daten,
Mehrbild-CT und nicht exakt als signed 16 Bit darstellbare HU
werden mit Diagnose abgelehnt.

### Startoptionen für die Darstellung

Der immersive Viewer verwendet beim normalen Start die
Front-to-back-Transferfunktion. Für einen Vergleich aktiviert
`--ez volume_mip true` die Maximumintensitätsprojektion.
Mit `--ez volume_clip true --ei clip_offset_mm 0` wird die Volumenhälfte
mit negativer lokaler Schichtkoordinate ausgeblendet. `clip_offset_mm`
verschiebt die Ebene relativ zur Volumenmitte. Für einen neuen Satz
Startoptionen die App vorher beenden.

Während des Imports zeigt das kopfbezogene Statusfeld die aktuelle Phase.
Nach jedem erfolgreichen Upload erscheint die Liege in der dann aktuellen
horizontalen Blickrichtung. Das Fußende startet 60 cm vor dem Betrachter
und die Oberkante 50 cm unter Augenhöhe.

- **Rechter Daumenstick** bewegt CT und Liege gemeinsam. Nach unten zieht
  er sie entlang der horizontalen Blickrichtung zurück, nach oben schiebt
  er sie vor, links und rechts versetzen sie seitlich. Die Szene kann
  dabei durch die Betrachterposition bewegt werden.
- **Linkes X** halten und den **rechten Daumenstick** nach oben oder unten
  bewegen, um CT und Liege gemeinsam zu heben oder zu senken.
- **Linker Daumenstick** dreht CT und Liege mit links oder rechts um ihre
  gemeinsame vertikale Achse. Nach oben vergrößert er beide, nach unten
  verkleinert er sie.
- **Beide seitlichen Grifftasten** halten und die Controller wie einen
  gemeinsam gehaltenen Gegenstand drehen. Das CT dreht sich frei um seine
  Mitte. Solange es gegenüber seiner Auflage gedreht ist, ist die Liege
  ausgeblendet. Beim Loslassen bleibt das CT in der gewählten Ausrichtung.
- **Rechtes B** drücken, um die Szene vor der aktuellen Kopfposition und
  horizontalen Blickrichtung neu zu platzieren. Die Schaltfläche **B RESET**
  lässt sich auch mit einem der Controllerstrahlen anvisieren und per
  Zeigefinger-Trigger auslösen. Die linke Menütaste setzt die Ansicht
  ebenfalls zurück, wenn OpenXR sie an die App liefert. Zoom 1×,
  CT-Ausrichtung, Hybridfenster, Hautanzeige und HU-Modus werden zurückgesetzt.
- **VOI ONLY** rechts neben **B RESET** stellt den gewählten Hybrid-Ausschnitt
  aufrecht und frontal bei 1,5× auf Augenhöhe vor den Betrachter. Beim
  Platzieren beträgt der Abstand zur vordersten Begrenzung der VOI-Box
  30 cm entlang der horizontalen Blickrichtung. Die aufrechte Ausrichtung
  blendet die Liege aus. Die Schaltfläche schaltet die Haut aus, und
  VOI-Rahmen, Greifen und übrige Steuerung bleiben verfügbar. Erneutes
  Auslösen zentriert den aktuell gewählten Ausschnitt vor der aktuellen
  Kopfposition.
- **HAUT AN / HAUT AUS** schaltet im Hybridmodus die Körperhülle um.
  Beim Annähern verblasst die sichtbare Hülle und bleibt innerhalb des
  Körpermodells ausgeblendet. CT und VOI-Rahmen bleiben bedienbar.
- **Linkes Y** wechselt pro Klick zwischen der Startdarstellung und den
  HU-Fenstern 120–500, 180–650 und 250–1200 HU sowie **SOFT 300+ HU**.
  Das schattierte Preset blendet Deckkraft oberhalb 300 HU allmählich ein
  und färbt dichtere Bereiche heller. Danach folgt wieder die Startdarstellung.
  Das aktuelle Preset steht unter den Schaltflächen. Dieselbe Auswahl
  wirkt auf das gesamte CT oder auf das Hybrid-VOI. Die Fenster
  selektieren nach HU und können Strukturen wie Knochen ebenfalls erfassen.

Jeder erfolgreiche Import startet bei 1:1. Der Anzeigezoom reicht von
0,5× bis 2× und skaliert um die Liegenmitte. Beim Loslassen bleiben
Position, Ausrichtung und Anzeigezoom im OpenXR-LOCAL-Raum erhalten.

Im Hybridmodus (`load_staged_hybrid=true`) mit einem der beiden
Touch-Controller auf das CT-Fenster (VOI) zielen. Der Rahmen leuchtet gelb.
Die seitliche Grifftaste gedrückt halten, den Controller im Raum bewegen
und die Taste zum Ablegen loslassen. Beim Ziehen ist der Rahmen grün.
Das Fenster bleibt am CT-Raster ausgerichtet und endet an dessen Rand.
Bei unterbrochenem Tracking den Griff loslassen und erneut zielen.
Für die alternative Bedienung den rechten Zeigefinger-Trigger abseits
der Schaltflächen halten und das Fenster mit den Daumensticks verschieben.
Diese Geste hat auch bei gehaltenem X Vorrang.

`--ei table_clearance_mm 5` setzt den Abstand der geschätzten posterioren
Kontaktfläche über der Liegenoberkante in Millimetern. Ohne Angabe gilt
5 mm. Bei zu wenigen zusammenhängenden Gewebeproben erscheint die Serie
ohne Liege.

Die reguläre APK und die Trial-APK starten pro Auge mit der vollständigen
OpenXR-Swapchain-Auflösung, die die Runtime empfiehlt. Für einen separaten
Vergleich setzt `--ei render_scale_percent 25` beide Maße auf 25 Prozent
der Empfehlung. Gültig sind ganze Zahlen von 20 bis 100.
Die Pixelmaße werden abgerundet und betragen mindestens je 1 Pixel.
Die Projektion übernimmt Pose und Sichtfeld weiterhin aus `xrLocateViews`.
Im Startprotokoll stehen `OpenXR render_scale_percent` und die tatsächlichen
Pixelmaße pro Auge. [OpenXR-Bildmaße](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrViewConfigurationView.html) · [OpenXR-Projektion](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrCompositionLayerProjectionView.html)

`--ei dicom_volume_factor` akzeptiert `1`, `2`, `4`, `8` oder `16` für das
Voxelraster einer über den DICOM-Picker importierten Serie. Die reguläre APK
verwendet Faktor `1` und damit das volle Raster. Pro Achse wird die Zahl der
Voxel durch den Faktor geteilt und aufgerundet. Die physische LPS-Ausdehnung
bleibt erhalten. MIP verwendet das Maximum jeder Ausgabezelle, die
Transferfunktion ein nach Überlappung gewichtetes Mittel, gerundet auf ganze HU.

Die mit `-PwithCtTrial=true` erzeugte Debug-APK `0.3.0-ct-viewer` startet
den immersiven DICOM-Viewer für einen Leistungstest mit Volumenfaktor `16`,
auch aus der Quest-Bibliothek. Das gröbere Raster verliert feine Strukturen.
Der Vulkan-Offscreen-Test mit der freigegebenen Serie erreichte bei
1680 × 1760 Pixeln pro Auge in fester Nahperspektive 13,98 ms GPU-Zeit
pro Stereopaar im 95. Perzentil. Bei 72 Hz stehen 13,89 ms je Bild zur
Verfügung. Die immersive Bildrate muss auf der Quest gemessen werden.
Explizite Startparameter überschreiben die Vorgaben für den jeweiligen Lauf.

#### Vorbereiteten CT-Ausschnitt starten

Die Debug-APK mit `-PwithCtTrial=true` lädt bei einem Kaltstart mit
`--ez load_staged_roi true` einen vorbereiteten Ausschnitt aus dem festen,
app-privaten Verzeichnis `no_backup/ct-trial-roi`. Der Start erwartet 300
Dateien `slice-<nummer>.dcm` und prüft das Quellraster von 138 × 138 × 300
Voxeln vor der Reduktion und dem Upload. Ohne weitere Startparameter
verwendet dieser Lauf den Faktor 2 und die volle Augenauflösung. Nach der
Platzierung zeigt die Statusanzeige `ROI 69X69X150`. Die Zahlen geben das
tatsächlich hochgeladene Raster an. Der normale Ordnerdialog bleibt
verfügbar und zeigt seine geladenen Raster mit der Kennung `DICOM` an.
[App-interner Speicher ohne Backup](https://developer.android.com/reference/android/content/Context#getNoBackupFilesDir()) · [Android run-as](https://android.googlesource.com/platform/system/core/+/master/run-as/run-as.cpp)

`roi_dir` auf den vom Mac-Tool `ct_roi` erzeugten Ausschnitt setzen. Der
ADB-Befehl überträgt das Archiv über die Standardeingabe direkt in das
private App-Verzeichnis. Er erwartet einen freien Zielordner und veröffentlicht
ihn erst nach erfolgreicher Extraktion.

```bash
COPYFILE_DISABLE=1 tar -C "$roi_dir" -cf - . | adb shell -T \
  'run-as org.livernavxr.research sh -c "set -e; umask 077; mkdir -p no_backup; test ! -e no_backup/ct-trial-roi; mkdir no_backup/ct-trial-roi.incoming; tar -xf - -C no_backup/ct-trial-roi.incoming; mv -T no_backup/ct-trial-roi.incoming no_backup/ct-trial-roi"'
adb shell am start -S -W -a android.intent.action.MAIN -c com.oculus.intent.category.VR \
  -n org.livernavxr.research/.MainActivity --ez load_staged_roi true --ei render_scale_percent 100
```

Das Startprotokoll meldet `M3 unregistered DICOM volume ready`.
Das Headset zeigt beim Faktor 1 `ROI 138X138X300`. Erst nach der
Platzierung die Frame-Messwerte der
immersiven App auswerten. Der vorbereitete Ausschnitt dient als
geometrisch definierter Ausschnitt der Eingabeserie.

Für einen ausdrücklich gewählten lokalen Quellbaum akzeptiert der
Gradle-Build auch `-PdcmtkSourceDir=/absoluter/pfad/dcmtk-3.7.0`.
Diese Einstellung ersetzt den Archivdownload und dessen
Prüfsummenprüfung nur für diesen Build. Der Quellbaum muss den
Android-Buildpatch bereits enthalten. Bei selbst entpackten Quellen:

```bash
project_dir="$PWD"
(cd /absoluter/pfad/dcmtk-3.7.0 &&
  cmake -P "$project_dir/native/core/dcmtk_no_emulator.cmake")
```

## M4 · Kameraprobe auf der Quest 3

`-PwithCameraProbe=true` baut das Debug-Paket
`org.livernavxr.research.cameraprobe` mit der Versionskennung
`0.3.0-camera-probe-apriltag`. Es kann neben der regulären App installiert
werden. Der Marker-Detektor verwendet AprilTag v3.4.5 (`94be783`),
BSD-2-Clause, mit der Familie `tag36h11`. Das APK enthält die unveränderte
Lizenz als `assets/licenses/AprilTag-BSD-2-Clause.txt`.
[AprilTag-Release](https://github.com/AprilRobotics/apriltag/releases/tag/v3.4.5) · [Upstream-Lizenz](https://github.com/AprilRobotics/apriltag/blob/v3.4.5/LICENSE.md)

CMake prüft beim Download und bei lokaler Bereitstellung dieselbe
SHA-256 `3749f48220db78c29c375a373861f4e1f4138e5dbae3c298584e96cfcc556515`.
Der Offline-Build verwendet das unveränderte [AprilTag-Quellarchiv](https://codeload.github.com/AprilRobotics/apriltag/tar.gz/refs/tags/v3.4.5)
und hier den optionalen lokalen DCMTK-Quellbaum.

```bash
./android/gradlew --project-dir android --offline --no-daemon \
  -PwithCameraProbe=true -PapriltagArchive=/absoluter/pfad/apriltag-v3.4.5.tar.gz \
  -PdcmtkSourceDir=/absoluter/pfad/dcmtk-3.7.0 :app:assembleDebug
apk=android/app/build/outputs/apk/debug/app-debug.apk
"$ANDROID_HOME/build-tools/36.0.0/apksigner" verify --verbose "$apk"
python3 android/verify_apk.py --camera-probe "$apk"
```

Beide Debug-Builds schreiben an denselben Ausgabepfad. Für beide APKs
die zuerst gebaute Datei separat ablegen.

Nach Freigabe der Geräteinstallation die geprüfte Probe per ADB installieren
und die 2D-Diagnose direkt öffnen:

```bash
adb install -r "$apk"
adb shell am start -W \
  -n org.livernavxr.research.cameraprobe/org.livernavxr.research.CameraProbeActivity
adb logcat -v threadtime -s LiverNavXR-Camera:I
```

System-Passthrough einschalten und das Headset auf einen leeren Testbereich
oder ein Phantom richten. Im Diagnosefenster zuerst
**Request headset camera access** wählen und die Android-Abfrage bestätigen.
**Start camera probe** startet danach einen einzelnen Burst. Das Log
meldet Geräte-Build, erkannte Kameraquellen, YUV-Format, Frame-Zeitstempel
und vorhandene Kalibrierungsmetadaten. `marker_frame` meldet die Anzahl der
2D-Funde für ein analysiertes Bild. `marker` nennt die ID und die vier
Ecken als Pixelpaare. `end` zählt analysierte, übersprungene und
fehlerhafte Bilder. Das [Abnahmeprotokoll](../docs/VALIDATION.md)
beschreibt die einzelnen Gerätetests.

### Passiven Marker vorbereiten

1. [A4-Druckvorlage für `tag36h11`, ID 0](../docs/fixtures/apriltag-tag36h11-id0-a4.pdf)
   in Schwarzweiß bei **100 % / tatsächlicher Größe** drucken.
2. Das äußere schwarze Quadrat horizontal und vertikal nachmessen. Die
   Sollkante beträgt 80 mm. Den umlaufenden weißen Rand auf dem Blatt
   lassen und den Ausdruck plan befestigen.
3. Den Marker in einer leeren Testumgebung oder am Phantom platzieren,
   gleichmäßig beleuchten und vollständig anvisieren. Einen Burst mit
   Marker und einen Burst in der leeren Testumgebung starten.
   Im Positivlauf nach `family=tag36h11 id=0` suchen.
