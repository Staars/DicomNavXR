# Projektstand am 26. November 2026

Alle Dateien des Starterpakets wurden gesichtet. Der Arbeitsordner ist ein lokales Git-Repository auf `main`. Der lokale Commit `3c155ee` dokumentiert den Stand bis M2. Der Host-C++20-Core enthält bisher nur geprüfte Speicherarithmetik. Die M1-Quellen liegen in `android/`, `native/xr/` und `shaders/`. Ein Netzwerklaufzeitpfad ist nicht vorgesehen. Meilenstein 1 ist funktional abgenommen. Die Geräteinstallation wurde gesondert freigegeben.

| Prüfung | Ergebnis |
| --- | --- |
| Host | Apple M4, 24 GB, arm64, macOS 27.2.1 laut `sw_vers`, rund 85 GiB frei |
| Buildwerkzeuge | AppleClang 21.0.0.21000401, Command Line Tools, CMake 4.5.1, Ninja 1.13.2, glslangValidator 16.6.0 |
| Java | Android Studio vorhanden, gebündeltes OpenJDK 25.0.4.1 startet direkt. System-Java findet keine Runtime. JDK 17 für den vorgeschlagenen Buildpfad noch bereitzustellen. |
| Android SDK | Standardpfad fehlt, SDK-Umgebungsvariablen leer, `sdkmanager` nicht im PATH. Einen abweichenden Studio-SDK-Pfad in M1 prüfen. |
| ADB | Homebrew-Binary vorhanden. Versionsabfrage scheitert in dieser Sandbox beim Anlegen von `~/.android`, auch mit temporärem `ANDROID_USER_HOME`. Geräteverbindung ungeprüft. |
| Shell | `~/.zshenv` verweist auf fehlendes `~/.cargo/env`. Host-Build lief trotz Startmeldung. |
| Host-Tests | 1/1 bestanden, einschließlich 500 MiB für das Referenzvolumen, Null-Dimension und Überlauf. |
| Android-Build | Lokaler Build erfolgreich. ARM64-Debug-APK, Signatur und zusammengeführtes Manifest geprüft. |
| Quest-Hardware | Start, Stereo, Forschungsstatus, Passthrough und Rückkehr nach App-Wechsel vom Nutzer bestätigt. Erzwungener opaker Kaltstart und sichtbarer Fallback vom Nutzer bestätigt. Simulierter Ausfall und opake Frame-Einreichung durch Geräte-Log belegt. Geräte-Build, Runtime und erster Passthrough-Stereoframe im Kaltstartlog belegt. |

## Reproduktion des Host-Tests

```bash
build_dir=$(mktemp -d /tmp/livernav-host.XXXXXX)
cmake -S . -B "$build_dir" -G Ninja
cmake --build "$build_dir"
ctest --test-dir "$build_dir" --output-on-failure
```

## Wiederaufnahme

Zuerst AGENTS.md, MASTER_PROMPT.md, ROADMAP.md und diesen Stand lesen. Je Arbeitspaket Architekturentscheidungen in ARCHITECTURE.md oder einem verlinkten Entscheidungsprotokoll ergänzen. In STATUS.md Datum, Änderungen, Befehle, Ergebnisse und Restprobleme festhalten. Abhängigkeiten mit Version, Quelle und Lizenz dokumentieren. Gerätestand und Testprotokolle nach VALIDATION.md erfassen. Vor Installation auf der Quest Zustimmung einholen. Den Git-Stand vor der Wiederaufnahme prüfen.

## Planreview

Die Befunde aus dem Astra-high-Review sind eingearbeitet. Die [Roadmap](ROADMAP.md) enthält Abnahmekriterien für den immersiven Kaltstart, den erzwungenen VR-Fallback und Ausfälle von Passthrough, lokale DICOM-Quellen und XR-Referenzraumwechsel. Anforderungen und Architektur beschränken DICOM auf synthetische Serien und Phantomaufnahmen. Die Überarbeitung betrifft die Planung. Host-, Build- und Gerätestatus stehen oben.

## M1 · Host-Nachprüfung und Buildumgebung

- Host erneut in einem frischen temporären Ninja-Build konfiguriert und gebaut. CTest meldete 1/1 bestanden.
- Die Shell konnte die Download-Hosts `dl.google.com`, `services.gradle.org`, `raw.githubusercontent.com` und `api.adoptium.net` nicht auflösen. Das Android SDK, das NDK und ein lokales JDK 17 wurden in den geprüften Standardpfaden nicht gefunden.
- Der Gradle-Wrapper aus der installierten Android-Studio-Vorlage wurde gegen die offizielle Gradle-Prüfsummenliste geprüft. Der Wrapper-JAR und die von ihm gestartete Gradle-Distribution sind getrennt versioniert. [Gradle-Prüfsummen](https://gradle.org/release-checksums/)
- Das [M1-Abnahmeprotokoll](VALIDATION.md) unterscheidet statische Artefaktprüfung, tatsächliche Geräteläufe und simulierten Passthrough-Ausfall.

## M1 · Implementierung und Verifikation

- Die Android-App konfiguriert einen immersiven Quest-3-Einstieg, JNI-Fehleranzeige, Khronos-Loader via Prefab und C++20 für `arm64-v8a`. Die native Szene verwendet eine OpenXR-Sitzung, zwei Vulkan-Swapchains, asymmetrische Stereo-Geometrie und einen sichtbaren Forschungshinweis.
- Passthrough wird nach Extension- und Systemprüfung als Untergrund eingebunden. Die Launch-Option `force_opaque` erzwingt VR. `simulate_passthrough_failure` schaltet nach 180 eingereichten Stereo-Frames mit Passthrough über den Laufzeitfehlerpfad auf VR um.
- Beide GLSL-Shader wurden auf dem Host mit `glslangValidator -V --target-env vulkan1.0` kompiliert und mit `spirv-val --target-env vulkan1.0` geprüft. Das bestätigt die Shader-Module mit dem Host-Compiler. NDK-Shader-Kompilierung und Grafikpipeline auf der Quest sind offen.
- Die Syntax von `android/gradlew` wurde geprüft. Der APK-Prüfer wurde mit einem synthetischen Archiv und Manifest ausgeführt. Er akzeptierte die erwartete Struktur und lehnte eine Internetberechtigung ab. Die Prüfung des tatsächlichen APK folgt nach dem Build.
- `./android/gradlew --project-dir android --no-daemon :app:assembleDebug` wurde zum Wrapper-Test mit dem Android-Studio-JBR und temporärem Gradle-Cache ausgeführt. Der Wrapper meldete `UnknownHostException: services.gradle.org` vor Projektkonfiguration. Die vorgesehene Build-Toolchain verwendet JDK 17 und benötigt die gepinnten Android-Pakete.
- Build-Kommandos, Versions- und Lizenzliste sowie ADB- und Log-Befehle stehen in der [Android-Anleitung](../android/README.md). Nächster Schritt ist der Build in einer Umgebung mit den benötigten Paketen und Download-Zugriff oder vorbefülltem Cache. Anschließend APK prüfen und vor der Geräteinstallation die Freigabe einholen.

## M1 · Korrekturen aus dem Code-Review

- Der Frame-Loop rendert nach `XR_FRAME_DISCARDED` den neu begonnenen Frame, sofern `shouldRender` und die übrigen Bedingungen erfüllt sind. Der Rückgabewert bezieht sich auf den vorigen, noch offenen Frame. [Khronos `xrBeginFrame`](https://registry.khronos.org/OpenXR/specs/1.1/man/html/xrBeginFrame.html)
- Der Stereo-Renderer typisiert Transformationen zwischen lokalem XR-Raum, Auge, Kopf und Clip Space. Die Komposition verlangt einen übereinstimmenden Zwischenraum. Das GLSL-Push-Constant-Layout bleibt bei 64 Byte.
- Host-CTest meldete 1/1 bestanden. Ein separater C++20-Compilercheck bestätigte gültige Komposition und Inversion sowie die Ablehnung vertauschter oder inkompatibler Transformationen. Android-Build und Quest-Abnahme stehen aus.

## M1 · Erneuter Toolchain-Check

- Beim erneuten Build-Anlauf fehlen JDK 17, der SDK-Standardpfad und ein lokaler Gradle-Cache weiterhin. Shell-Anfragen an `services.gradle.org` und `dl.google.com` scheitern erneut bei der DNS-Auflösung. Der Android-Build bleibt bis zur Bereitstellung der Toolchain und der Build-Abhängigkeiten blockiert.

## M1 · Android Studio hat das SDK-Grundpaket installiert

Am SDK-Standardpfad sind Plattform `android-37.0`, Build Tools 36.0.0 und Platform-Tools vorhanden. Für den gepinnten M1-Build fehlen weiterhin Plattform 34, Build Tools 35.0.0, NDK 27.0.12077973, CMake 3.22.1 und ein auffindbares JDK 17. Die Command-Line Tools sind für die dokumentierte APK-Prüfung erforderlich. Der erneute Wrapper-Start mit Android Studios JBR brach vor Projektkonfiguration mit `UnknownHostException: services.gradle.org` ab.

## M1 · SDK-Pakete nachinstalliert

Android API 34 und die SDK Command-line Tools sind vorhanden. Installiert sind außerdem NDK 30.0.16248370 und Build Tools 36.0.0. Für M1 fehlen Build Tools 35.0.0, NDK 27.0.12077973, CMake 3.22.1 und JDK 17. Der Gradle-Download bleibt aus dieser Sitzung durch DNS blockiert.

## M1 · Gepinnte Android-Pakete vorhanden

API 34, Build Tools 35.0.0, NDK 27.0.12077973, CMake 3.22.1 und die Command-line Tools sind am SDK-Standardpfad vorhanden. JDK 17 wurde in den geprüften Pfaden nicht gefunden. Der Gradle-Downloadhost bleibt in dieser Sitzung nicht auflösbar. Der erste APK-Build benötigt ein lokales JDK 17 und einen Terminal-Lauf mit Downloadzugriff.

## M1 · Debug-APK gebaut und geprüft

Der lokale Terminal-Build erzeugte am 26. November 2026 um 09:17 Uhr die Datei
`android/app/build/outputs/apk/debug/app-debug.apk` (3.303.376 Byte).
Das installierte macOS-JDK ist OpenJDK 17.0.21.1 von Homebrew.
`apksigner verify --verbose` bestätigte APK Signature Scheme v2.
`android/verify_apk.py` bestätigte ARM64-ELF-Bibliotheken, OpenXR-Loader,
beide SPIR-V-Assets und den immersiven Launcher-Eintrag samt Runtime-Abfragen.
Das zusammengeführte Manifest enthält keine Internetberechtigung.
SHA-256 der geprüften APK ist
`b5d87a70669ad3642e5bdbe25e640055c94ffd51f49774ef7d65577555acce6b`.

Die Installation wurde gesondert freigegeben. Die Codex-Sandbox blockierte
den ADB-Dienst. Der Nutzer führte die Installation lokal aus und bestätigte,
dass die App auf der Quest startet. Der Nutzer bestätigte Stereo-Parallaxe bei Kopfbewegung, den sichtbaren
Forschungsstatus, Passthrough und die Rückkehr zur Szene nach App-Wechsel.
Der Nutzer bestätigte den erzwungenen opaken Kaltstart und den sichtbaren Wechsel von Passthrough zur opaken Stereoszene im simulierten Ausfalltest.

### Quest 3 · Simulierter Passthrough-Ausfall

Am 26. November 2026 meldete `am start -W` für
`simulate_passthrough_failure=true` den Kaltstart `Status: ok`.
Das bereitgestellte Geräte-Log zeigt das künstliche Fehlerereignis nach 180
Passthrough-Stereoframes um 11:53:30.395 Uhr, die Umschaltung auf opakes VR
und um 11:53:30.406 Uhr die erste erfolgreiche Einreichung eines opaken
Stereoframes. Der Ausschnitt zeigt anschließend `STOPPING` und die
Zerstörung der OpenXR-Instanz. Horizon-OS- und Runtime-Version fehlen im
Ausschnitt.

Die Quest meldet für `ro.build.display.id` den Wert `UP1A.231005.007.A1`.
Der anschließende Logabruf lieferte keine Zeilen zur OpenXR-Runtime oder den
aktivierten Extensions. Die Horizon-OS-Version und OpenXR-Startdiagnostik
sind damit noch nicht erfasst.

### Quest 3 · Kaltstart und M1-Abnahme

Der Kaltstart am 26. November 2026 auf der Meta Quest 3 meldete den
inkrementellen Geräte-Build `53145330026600520`, Display-ID
`UP1A.231005.007.A1` und OpenXR-Runtime `Oculus 210.137.0`. Die
separate Horizon-OS-Anzeigeversion wurde nicht erhoben. Aktiviert waren
`XR_KHR_android_create_instance`, `XR_KHR_vulkan_enable2` und
`XR_FB_passthrough`. Die App initialisierte Vulkan 1.0 auf Adreno 740
und legte je Auge eine Swapchain mit 1680 × 1760 Pixeln, drei Bildern
und Format-ID 43 an. Das Log meldet `READY` um 11:56:01.001 Uhr und
`First stereo frame submitted (passthrough)` um 11:56:01.095 Uhr.

M1 ist funktional abgenommen. Der Laufzeitfehler von Passthrough wurde
simuliert. Ein echter Runtime-Ausfall und der Dialog bei fehlgeschlagener
XR-Initialisierung wurden auf diesem Gerät nicht gezielt ausgelöst.
Nächster Meilenstein ist M2 mit synthetischem 16-Bit-CT, Vulkan-Ray-Casting,
orthogonaler MPR und einer GPU-Performance-Baseline.

## M2 · Synthetisches CT, Ray Casting und MPR

- Die Android-Quellen für Version 0.2.0 enthalten das deterministische
  16-Bit-HU-Phantom, stereoskopisches Vulkan-Ray-Casting als perspektivische
  Maximumintensitätsprojektion und drei orthogonale MPR-Schnitte. Vorschau
  (128 × 128 × 250) und Benchmark (512 × 512 × 1000) verwenden dieselbe
  physische Ausdehnung von 384 × 320 × 500 mm.
- Das Benchmark-Profil protokolliert Bildformat, Texturgrenzen,
  Speicherzuweisungen, Zeitmessungen und Thermalstatus. Der
  Runtime-Zähler für verworfene Compositor-Frames ist optional und wird
  getrennt von geschätzten Lücken der OpenXR-Anzeigezeit erfasst.
- **Host** · CTest 2/2 bestanden. Der Host-Test vergleicht die 4.096.000
  Vorschauvoxel mit einer unabhängigen Referenz. Der Referenzexport hat
  sechs PGM-Dateien erzeugt. Befehle und Achsen stehen im
  [M2-Abnahmeprotokoll](VALIDATION.md).
- **Android nativ** · CMake 3.22.1 und NDK 27.0.12077973 kompilierten und
  linkten die ARM64-Bibliothek mit dem gecachten OpenXR-Loader 1.1.54.
  Die vier GLSL-Shader wurden mit dem NDK-`glslc` für Vulkan 1.0
  kompiliert und mit `spirv-val` geprüft.
- **Android APK** · Gradle 8.11.1 startete aus einem temporären Offline-Cache.
  Der Gradle-Daemon scheiterte beim Binden des lokalen Sockets mit
  `Operation not permitted`. Die APK im Debug-Ausgabeverzeichnis ist
  weiterhin das M1-Artefakt (0.1.0). Der aktualisierte APK-Prüfer erkennt
  dort die fehlenden Phantom-Shader. Der nächste Lauf erfolgt mit dem
  [Android-Buildbefehl](../android/README.md) im lokalen Terminal.
- **Quest** · M2 wurde nicht installiert. Die Prüfung der GPU-Ausgabe
  gegen die Referenz sowie Laufzeit-, Speicher- und Thermalwerte für die
  500-MiB-Baseline stehen aus. Vor der Installation der M2-APK Freigabe
  einholen.

### M2 · Review-Korrektur der Maximumintensitätsprojektion

Der Fragmentshader traversiert Voxelgrenzen vom rasterisierten
Austrittspunkt in Richtung Auge. Er wertet Voxel mit einem sichtbaren
Strahlsegment positiver Länge aus. Bei gleichen HU bestimmt das
augennächste Segment die Tiefe. Die drei MPR-Pfade bleiben unverändert.

Der gezielte schräge Vorschau-Strahl durch Voxel `(60,67,100)` liefert
1200 HU. Die vorherige Abtastung lieferte 50 HU. Sol high prüfte einen
CPU-Nachbau gegen unabhängige Voxel-Schnittberechnungen mit Randfällen
und 10.000 Zufallsstrahlen. Astra high bestätigte die Schnittrechnung
für den Regressionsfall unabhängig und meldete keinen blockierenden
Befund. Die Volumenbox muss weiterhin einen rasterisierbaren Austritt
vor der hinteren Clipping-Ebene liefern.

Host-CTest 2/2 bestanden. Der NDK-Shadercompiler und `spirv-val`
prüften den korrigierten Shader für Vulkan 1.0. APK-Build,
Shader-Ausführung und GPU-Laufzeit auf der Quest stehen aus.

### M2 · Debug-APK gebaut und geprüft

Der lokale Build erzeugte am 26. November 2026 um 12:16 Uhr
`android/app/build/outputs/apk/debug/app-debug.apk`, Version 0.2.0
(Code 2). Die APK-v2-Signatur ist gültig. `verify_apk.py` bestätigte
ARM64, OpenXR-Loader, alle vier Shader und das immersive Manifest ohne
Internetberechtigung. Der eingebettete Phantom-Fragmentshader ist
bytegleich mit dem direkt aus dem korrigierten Quelltext kompilierten
Shader und bestand die Vulkan-1.0-SPIR-V-Validierung. APK-SHA-256
`ecba86cc26b96755ac2794ea09cf92c68dd55045552ec5b412b97c52952c0d58`.
Die Quest-Installation wurde lokal mit `Success` abgeschlossen. `dumpsys package` bestätigte Version 0.2.0, Code 2, minSdk 32 und targetSdk 34. Sichtprüfung und Benchmark stehen aus.

Der Nutzer bestätigte auf der Quest 3 die sichtbare CT-Projektion und
alle drei beschrifteten MPR-Schnitte in der Vorschau. Der Bildvergleich mit den Host-Referenzen steht aus. Die erste 500-MiB-Messung folgt unten.

### M2 · Erste 500-MiB-Baseline auf der Quest 3

Am 26. November 2026 startete die geprüfte APK 0.2.0 mit
`baseline_500mib=true` und Passthrough. Das Gerät unterstützte das
`R16_SINT`-Bild mit 512 × 512 × 1000 Voxeln. 500 MiB Nutzdaten
belegten 507,8 MiB Vulkan-Bildspeicher. Der Staging-Puffer belegte
16 MiB. Generierung und Upload dauerten rund 2,78 s. Die Runtime meldete
90 Hz und ein Framebudget von 11,111 ms.

| Messfenster | Eingereichte Frames | GPU Mittel / Maximum | CPU-Thread Mittel | Geschätzte Lücken | Gemeldeter Compositor-Zähler am Fensterende |
| --- | ---: | ---: | ---: | ---: | ---: |
| Bis 10,1 s | 102 | 94,290 / 214,961 ms | 0,793 ms | 820 | 142 |
| Bis 20,1 s | 392 | 15,079 / 269,876 ms | 0,608 ms | 513 | 220 |

In beiden Fenstern meldete Android Thermalstatus 0 und Headroom 0,501.
Der Nutzer beobachtete starkes Ruckeln. In beiden Fenstern lag die
mittlere GPU-Zeit über dem 90-Hz-Budget. Die volle Auflösung ist damit
als ladbar belegt, das Performanceziel wurde verfehlt.

### M2 · Beschleunigter Renderpfad 0.2.1

Die MIP traversiert jetzt 8 × 8 × 8 große Voxelblöcke in Blickrichtung.
Eine Zusatztextur enthält die exakten Blockmaxima und ist im großen
Profil 64 × 64 × 125 Texel groß (1.024.000 Byte Texeldaten). Blöcke,
die den aktuellen sichtbaren Höchstwert nicht übersteigen können,
werden übergangen. Die übrigen Blöcke verwenden Voxelgrenzen-
Traversierung. HU-Textur, Darstellungsfenster und MPR sind unverändert.

- CTest 2/2 bestanden, einschließlich vorzeichenbehafteter Blockmaxima
  und unvollständiger Randblöcke.
- Ein CPU-Vergleich der beiden Traversierungen fand in 300.000
  Zufalls- und Randfallstrahlen sowie 25.929 Strahlen des großen
  Datensatzes keine Abweichung bei sichtbaren HU oder Tiefe. In der
  Stichprobe des großen Datensatzes sanken Texturzugriffe von rund
  16,26 auf 2,20 Millionen. Das sind Zählungen im CPU-Vergleich.
- Android-ARM64-Cross-Build und SPIR-V-Validierung der vier Shader
  bestanden. Die lokale APK 0.2.1 (Code 3) wurde gebaut. Signatur, ARM64,
  vier Shader und immersives Manifest wurden geprüft.
  SHA-256 ist `35dbfd4013083453fe71d22ad0e743aa2daf66f5ee1e06d9256a4092fb3034a8`.
- Der Nutzer meldete auf der Quest eine deutliche visuelle Verbesserung
  bei möglicherweise leichtem Rest-Ruckeln. Die erneute Messung steht
  aus. Das Logmerkmal `M2 mip traversal=brick_dda` identifiziert den
  optimierten Pfad.

### M2 · Weitere Quest-Messung mit Version 0.2.0

Der Nutzer meldete deutlich flüssigere Darstellung mit möglichem
Rest-Ruckeln. Im bereitgestellten Log wechselte die Runtime kurz auf
90 Hz und nach rund 0,1 s zurück auf 72 Hz. Die folgenden Fenster
liefen mit 13,889 ms Frameperiode.

| Messfenster | Eingereichte Frames | GPU Mittel / Maximum | CPU-Thread Mittel | Geschätzte Lücken | Compositor-Zähler am Fensterende |
| --- | ---: | ---: | ---: | ---: | ---: |
| Bis 10 s | 507 | 17,550 / 25,522 ms | 0,700 ms | 218 | 230 |
| Bis 20 s | 591 | 12,376 / 22,217 ms | 0,665 ms | 129 | 361 |
| Bis 30 s | 720 | 0,229 / 0,433 ms | 0,614 ms | 0 | 361 |

Thermalstatus 0 und Headroom 0,488 blieben in diesem Ausschnitt gleich.
Der Wechsel des Renderingaufwands im dritten Fenster ist nicht
geklärt. Der Ausschnitt enthält keine Startzeile zum Renderpfad oder
Datensatz und keine Angaben zur Blickrichtung. Die Prozess-ID 982 entspricht dem
Lauf vor dem Update. Die anschließende Paketabfrage bestätigte Version 0.2.0 (Code 2). Für den Vergleich
erneut den 500-MiB-Kaltstart inklusive Pfad- und Auflösungslog erfassen
und das ganze Volumen im Blick behalten. Das 90-Hz-Ziel bleibt offen.

### M2 · Zweiter Quest-Lauf bei 72 Hz

Der Nutzer stellte einen weiteren 30-s-Lauf bereit. Die aktive Rate
war in allen drei Fenstern 72 Hz (13,889 ms). Thermalstatus 0 und
Headroom 0,463 blieben gleich.

| Messfenster | Eingereichte Frames | GPU Mittel / Maximum | CPU-Thread Mittel | Geschätzte Lücken | Compositor-Zähler am Fensterende |
| --- | ---: | ---: | ---: | ---: | ---: |
| Bis 10 s | 519 | 14,436 / 27,147 ms | 0,676 ms | 191 | 184 |
| Bis 20 s | 549 | 17,034 / 23,662 ms | 0,688 ms | 172 | 357 |
| Bis 30 s | 523 | 17,905 / 24,528 ms | 0,691 ms | 198 | 563 |

Im ersten Fenster waren außerdem sechs Stereo-Views ungültig.
Die durchschnittliche GPU-Zeit überschritt in allen Fenstern das Budget.
Der Logausschnitt beginnt nach der Initialisierung. Datensatz und
Renderpfad sind darin nicht erneut ausgewiesen. Die Prozess-ID ist
erneut 982. Die Paketabfrage bestätigte Version 0.2.0 (Code 2). Beide Nachmessungen
gehören daher zur Version ohne Blockmaxima. Die Quest-Messung für
0.2.1 steht aus. Eine zweite Blockebene wurde ausschließlich als
temporärer CPU-Prototyp untersucht.

### M2 · ADB wiederhergestellt und Start von 0.2.1 bestätigt

Der Nutzer schaltete den Quest-Entwicklermodus aus und wieder ein.
Danach funktionierte die USB-Debugging-Autorisierung wieder. Der Nutzer
bestätigte, dass Version 0.2.1 auf der Quest lief. Die 500-MiB-Messung
für diese Version steht aus. Die bisherigen Messreihen bleiben 0.2.0
zugeordnet.

### M2 · Bestätigte 90-Hz-Messung mit Version 0.2.1

Am 26. November 2026 bestätigte der Quest-Log den Datensatz
512 × 512 × 1000 und den Pfad `traversal=brick_dda`. Beide
Messfenster liefen bei aktiven 90 Hz und 11,111 ms Frameperiode.
Die Volumentextur belegte 532.480.000 Byte, die Blocktextur belegte
2.560.000 Byte GPU-Speicher für 1.024.000 Byte Texeldaten.
Generierung und Upload dauerten 3,10 s.

| Messfenster | Eingereichte Frames | GPU Mittel / Maximum | CPU-Thread Mittel | Geschätzte Lücken | Compositor-Zähler am Fensterende |
| --- | ---: | ---: | ---: | ---: | ---: |
| Bis 10 s | 897 | 8,236 / 12,339 ms | 0,645 ms | 6 | 9 |
| Bis 20 s | 896 | 8,352 / 12,055 ms | 0,630 ms | 5 | 15 |

Thermalstatus 0 und Headroom 0,512 blieben während des Ausschnitts
gleich. Die mittlere GPU-Zeit lag in beiden Fenstern innerhalb des
90-Hz-Budgets. Einzelspitzen und gemeldete Frame-Lücken blieben.
Die 20-s-Stichprobe belegt keine dauerhaft gehaltene 90-Hz-Bildausgabe.
Der längere Lauf entfällt auf Wunsch des Nutzers. Der
MPR-Sichtvergleich mit den Host-Referenzbildern wurde nicht bestätigt.

Für die sichtbare MPR-Abnahme wurden die Vorschau-Referenzen zusätzlich
als PNGs in `build/m2-reference/` ausgegeben. Die drei PNGs verwenden
das physische Seitenverhältnis der jeweiligen Ebene. CTest bestand beim
erneuten Referenzexport mit 2/2 Tests. Der Nutzer beendete die M2-Geräteprüfung nach der 20-s-Messung. Die
Langzeitstabilität wurde nicht geprüft.

## M3 · Implementierung und Verifikation

Die Quellen für APK-Version 0.3.0 enthalten eine lokale Ordnerauswahl
über Androids Storage Access Framework, einen DCMTK-Importer für
klassische unkomprimierte CT-Serien, eine Transferfunktion und
volumenlokales Clipping. Der Import validiert die LPS-Geometrie, ordnet
die Schichten räumlich und erhält exakt darstellbare signed-16-Bit-HU.
Die Testdaten sind ausschließlich synthetisch. Formate, Bedienung und
Buildvarianten sind in der [Android-Anleitung](../android/README.md)
beschrieben.

- Host-CMake ohne DCMTK erfolgreich. CTest 3/3 bestanden, einschließlich
  DICOM-Geometrie und HU-Validierung. Der unabhängige Python-Generator
  erzeugte reguläre, verschobene und unvollständige
  synthetische Testserien.
- Android-Ressourcen und JNI-Brücke mit API 34 und JDK 17 kompiliert.
  Die native Android-ARM64-Bibliothek mit deaktiviertem DCMTK-Decoder
  wurde mit NDK 27.0.12077973 gelinkt. Vier Shader bestanden NDK-
  Kompilierung und SPIR-V-Prüfung für Vulkan 1.0.
- Acht pixelgenaue Tests mit Android-SDK-SwiftShader auf dem Mac
  bestanden. Sie prüfen unter anderem MIP, Transferfunktion,
  Teilvoxel-Clipping und MPR mit einem direkt erzeugten HU-Testvolumen.
  Der Softwaretest verwendet keinen Quest- oder DICOM-Dateipfad.
- Das vollständige DCMTK-Archiv steht in dieser Sitzung nicht zur
  Verfügung. Shell-Downloads scheitern bei der DNS-Auflösung. Der
  vollständige Host-Decodertest und die APK mit aktivem Import stehen
  aus. Picker, Offline-Import und Ablehnung fremder Quellen sind auf
  der Quest zu prüfen. Es wurde keine M3-APK installiert.

### M3 · Vollständiger Build mit lokalem DCMTK-Quellbaum

Auf ausdrücklichen Wunsch wurde die vorhandene entpackte
`dcmtk-3.7.0.tar` als lokaler Quellbaum verwendet. Die offizielle
Archivprüfung wurde für diesen Lauf übersprungen. Die reguläre
Download-Konfiguration verwendet weiterhin den veröffentlichten Hash.
Der lokale TAR-SHA-256 zur Identifikation lautet
`877722c22e791597e019cb3252f0b40508ceac63aeddf4f27863e6cd9202f29f`.

Der erste vollständige Build zeigte eine feste Link-Abhängigkeit von
`ofstd` auf `oficonv` und eine fehlende Android-Konstante für das
DCMTK-Standard-Temp-Verzeichnis. Nach diesen Korrekturen wurden auf
macOS **7/7 CTests** bestanden. Darunter sind das Einlesen der
synthetischen CT-Serie mit LPS- und HU-Referenzwerten sowie die
Ablehnung fehlender und versetzter Schichten, gemischter Serien
und doppelter Instanzen. Der direkte Android-NDK-Build mit aktivem
DCMTK linkte `liblivernavxr.so` als AArch64-ELF.
Gradle-APK und Quest-Import stehen aus. Der lokale Gradle-Build kann
den vorbereiteten Quellbaum mit `-PdcmtkSourceDir` verwenden.

Der Manifest-Merge mit Android Gradle Plugin 8.9.2
(Manifest Merger 31.9.2) und dem OpenXR-Loader-AAR 1.1.54 wurde
direkt geprüft. Das zusammengeführte Manifest enthält die lokale
Ordnerauswahl, den Dokumentprovider, beide OpenXR-Broker-Authorities
und beide OpenXR-Dienstabfragen. Es fordert keine Internetberechtigung an.

### M3 · APK 0.3.0 gebaut und geprüft

Der lokale Gradle-Build mit DCMTK aus dem vorbereiteten Quellbaum war
erfolgreich. Die SDK-XML- und CTest-Emulationsmeldungen waren Warnungen.
Die APK-Signatur und die Manifestabfragen für OpenXR und den lokalen
Ordnerdialog wurden geprüft. Der ARM64-Payload enthält die DCMTK-
Dateiobjekte und die JNI-Importfunktion. Das Manifest fordert keine
Internetberechtigung an. APK-SHA-256
`6d21a1d2a7c5a5b6fe83d6d2f02513b09bda8c50a1bd5f5641c25f0ba31a1bd0`.
Die drei synthetischen Serien wurden unter `build/m3-fixtures` erzeugt.
Installation und Quest-Import stehen aus.

### M3 · Manueller Start auf der Quest 3

Der Nutzer bestätigte am 27. November 2026 die manuelle Installation
und den Betrieb von v0.3.0 auf der Quest 3. Auf die anschließende
Anleitung zum DICOM-Test meldete er „funktioniert“. Die Rückmeldung
wird als Bestätigung des regulären DICOM-Imports gewertet. Der Nutzer
bestätigte anschließend, dass die Quest beide synthetischen
Negativfälle `irregular` und `missing` wie erwartet ablehnt.
