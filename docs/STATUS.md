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

Die Befunde aus dem Astra-high-Review sind eingearbeitet. Die [Roadmap](ROADMAP.md) enthält Abnahmekriterien für den immersiven Kaltstart, den erzwungenen VR-Fallback und Ausfälle von Passthrough, lokale DICOM-Quellen und XR-Referenzraumwechsel. Zum Zeitpunkt des Reviews war DICOM auf synthetische Serien und Phantomaufnahmen beschränkt. Seit dem 1. Dezember 2026 gilt der erweiterte Rahmen für lokale CT-Forschung. Die Überarbeitung betrifft die Planung. Host-, Build- und Gerätestatus stehen oben.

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

## M4 · Kamera-Machbarkeit

Die angeschlossene Quest 3 meldete über ADB Android 14 und den
Build-Inkrementalwert `53145330026600520`. Die Paketverwaltung führt
`horizonos.permission.HEADSET_CAMERA`. Der Kamerazugriff der App und
die tatsächlich verfügbaren Metadaten müssen am Gerät geprüft werden.

Der erste Diagnoseschritt ist ein separates Debug-Paket
`org.livernavxr.research.cameraprobe` mit Version `0.3.0-camera-probe`.
Es fordert die Headset-Kamera-Berechtigung an und öffnet beim expliziten
Start der Messung eine über die Meta-Vendor-Tags identifizierte RGB-Kamera.
Pro Burst werden bis zu acht YUV-Bildzeitstempel mit Camera2-Ergebnissen
abgeglichen. Protokolliert werden Metadaten, keine Bildinhalte. Der
Diagnosepfad koppelt weder Kamera- noch Markerposen an die XR-Anzeige.

- **Host** · Mit lokalem DCMTK 7/7 CTests bestanden.
- **Android** · Beide Offline-Debug-Builds und APK-Prüfungen bestanden.
  Der reguläre Build enthält keine Kameraberechtigung. Die signierte
  Diagnose-APK liegt unter `build/m4/camera-probe.apk`.
- **Quest** · ADB-Geräteabfrage erfolgreich. Die Diagnose-APK wurde
  nach Freigabe installiert (`Success`). ADB meldete `Status: ok`
  beim Kaltstart von `CameraProbeActivity`.

### M4 · Erster Kamera-Burst auf der Quest 3

Am 27. November 2026 protokollierte die App die Erteilung von
`HEADSET_CAMERA` und erkannte die beiden Passthrough-RGB-Kameras anhand
der Meta-Vendor-Tags (ID 50 links und ID 51 rechts auf diesem Gerät).
Die linke Kamera lieferte acht Bilder in `YUV_420_888` bei 1280 × 960.
Alle acht Bildzeitstempel stimmten mit den Capture-Ergebnissen überein
und stiegen streng monoton.

- Sensor-Intrinsics `fx, fy, cx, cy, skew` in Pixeln:
  `[1164.7283, 1164.7283, 870.2019, 868.0207, 0.0]`.
  Sensorfläche 1728 × 1728, gemeldeter Stream-Crop
  `Rect(0, 216 - 1728, 1512)`, Sensororientierung 0°. Die Kamera
  lieferte keinen Verzerrungswert. Die Projektion in die Stream-Pixel
  muss gegen ein Kalibriermuster geprüft werden.
- Lens-Pose-Referenzwert `1`, Rotation in XYZW
  `[-0.9953617, 0.0026193936, -0.0036621147, 0.09609781]`,
  Translation in Metern `[-0.031976625, -0.017738238, -0.06278466]`.
  Eine Transformation zum OpenXR-View-Raum ist damit noch nicht belegt.
- Zeitbasis `UNKNOWN_sensor_only`. Der Abgleich belegt die
  Zuordnung zu den Capture-Ergebnissen derselben Kamera.
  Aus diesem Lauf lassen sich keine Aufnahme-zu-XR-Latenzen ableiten.

Weitere Geräteprüfungen zu verweigerter Berechtigung, Pause und
Wiederstart sowie Marker- und Referenzmessungen sind offen.

### M4 · Passive 2D-Markerdetektion

Die Diagnoseversion `0.3.0-camera-probe-apriltag` verarbeitet YUV-Luma
mit AprilTag 3.4.5, Familie `tag36h11`. Sie protokolliert ID und vier
Eckpunkte in den gelieferten Bildpixeln mit dem Sensorzeitstempel.
Bei belegtem Worker zählt sie ausgelassene Frames separat. Die
[A4-Vorlage](fixtures/apriltag-tag36h11-id0-a4.pdf) enthält ID 0 mit
80 mm nominaler schwarzer Außenkante. Pose und Registrierung sind
Gegenstand späterer Versuche.

- **Host** · 7/7 vorhandene CTests mit lokalem DCMTK bestanden.
  Ein JNI-Smoke-Test mit gerasterter A4-Vorlage erkannte ID 0
  und vier Ecken innerhalb von 0,5 mm der Vektorkanten. Eine
  leere Fläche lieferte null Treffer. Ungültige Puffer wurden
  abgewiesen.
- **Android** · Offline-Build und APK-Prüfung für beide Varianten
  bestanden. Die signierte Diagnose-APK unter
  `build/m4/camera-probe-apriltag.apk` enthält den ARM64-Detektor
  und seine BSD-2-Clause-Lizenz. Der Standard-Build enthält weder
  Detektor noch Kameraberechtigung.
- **Quest** · Der AprilTag-Positivlauf und der Lauf ohne Marker
  sind zurückgestellt. Die aktualisierte AprilTag-Diagnose wurde
  nicht installiert. Vorrang hat der Leistungsnachweis für große
  importierte CT-Volumen.

### CT-Leistung · Unbeaufsichtigter OpenXR-Start

Der ADB-Kaltstart von v0.3.0 mit `baseline_500mib=true` initialisierte
OpenXR und Vulkan auf der Quest 3. Android meldete direkt danach
`paused/stopped`. Für den neuen Prozess waren kein eingereichtes
Stereo-Frame und keine GPU-Frame-Messung im Log vorhanden.

### CT-Leistung · Offscreen-Vergleich auf der Quest 3

Der separat gebaute NDK-Benchmark importierte beide Serien mit
dem App-Importer. Er verwendete den App-Renderer und byteidentische
SPIR-V-Shader. Gemessen wurden 60 feste Bildpaare je Modus nach
zwölf Warmpaaren auf der Adreno 740. Die Werte sind die Summe
der GPU-Zeiten beider Ansichten einschließlich MPR in ms (p95).
Offscreen-Zeiten enthalten kein OpenXR, Passthrough oder Compositing.

| Datensatz | Auflösung pro Ansicht | MIP | MIP mit Clip | Transfer | Transfer mit Clip |
| --- | ---: | ---: | ---: | ---: | ---: |
| Synthetisch, 512 × 512 × 1000 | 1680 × 1760 | 7,43 | 2,89 | 31,15 | 12,82 |
| Freigegebene deidentifizierte CT-Serie, 512 × 512 × 1482 | 1680 × 1760 | 71,08 | 32,34 | 162,52 | 83,31 |
| Dieselbe CT-Serie | 840 × 880 | 23,26 | 10,97 | 44,90 | 22,82 |
| Dieselbe CT-Serie | 420 × 440 | 10,27 | 3,14 | 12,65 | 6,03 |
| Dieselbe CT-Serie | 336 × 352 | 6,98 | 2,47 | 8,25 | 3,77 |

Die lokale CT-Serie belegt 741 MiB für HU (Int16) und hat eine
Voxelgröße von 0,696 × 0,696 × 0,400 mm. Beim ersten Lauf dauerten
Import 3,76 s und GPU-Upload 0,60 s. Beide Serien erzeugten in
allen vier Modi Offscreen-Bilder. Der Datensatz blieb auf Mac und
Quest. Im Protokoll stehen nur technische Volumen- und Zeitwerte.

Die reale Serie überschreitet bei voller Auflösung in allen Modi
das Zeitbudget von 11,11 ms bei 90 Hz. Auch die halbierte Auflösung
reicht für unbeschnittenes MIP und Transfer nicht. Das ist ein
GPU-Befund für feste Ansichten. Die immersive Frame-Abnahme und
Sichtprüfung bleiben offen.

Host-Verifikation: 7/7 CTests, 262.144.000 HU-Werte der synthetischen
DICOM-Serie exakt mit dem eingebauten M2-Phantom verglichen, acht
Referenz-Pixelprüfungen auf Software-Vulkan bestanden.

### CT-Leistung · Kombinierte Render- und Volumenreduktion

Dieselbe lokale CT-Serie wurde mit den gleichen Offscreen-Ansichten
und 60 Bildpaaren je Modus gemessen. Faktor 2 ergibt 256 × 256 × 741
Voxel (92,625 MiB HU), Faktor 4 ergibt 128 × 128 × 371 Voxel
(11,594 MiB HU). Die physischen Außenkanten bleiben erhalten.
MIP verwendet das Maximum der überlappenden Quellvoxel, Transfer
das überlappungsgewichtete Mittel. Die Reduktion wirkt auch auf MPR
und verändert die Bilddetails.

| Faktor | Auflösung pro Ansicht | MIP | MIP mit Clip | Transfer | Transfer mit Clip |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 2 | 840 × 880 | 15,49 | 5,43 | 20,75 | 10,67 |
| 4 | 840 × 880 | 12,86 | 3,54 | 14,32 | 6,33 |
| 4 | 672 × 704 | 8,94 | 2,63 | 14,36 | 4,38 |
| 2 | 504 × 528 | 7,64 | 2,77 | 11,97 | 4,25 |
| 4 | 504 × 528 | 7,24 | 2,39 | 9,90 | 2,60 |
| 2 | 420 × 440 | 6,89 | 2,49 | 8,85 | 2,95 |

Für den ersten Headset-Vergleich Faktor 2 bei 25 % wählen. Beide
GPU-p95-Werte liegen dabei unter 11,11 ms. Transfer erreichte im
Maximum 10,27 ms GPU und 10,89 ms für das Offscreen-Bildpaar
einschließlich Wartezeit. Als visuellen Vergleich Faktor 4 bei 30 %
nutzen. Beide Einstellungen brauchen noch einen immersiven Test.

Host-Tests 3/3 ohne und 7/7 mit DCMTK bestanden. Der Android-Build
`0.3.0-ct-trial` ist signiert und geprüft und unter
`build/ct-trial/app-ct-trial.apk` lokal abgelegt. Die CT-Serie liegt
für den Dateidialog auf der Quest unter `Documents/LiverNavXR/ct-preview`.
Die Trial-APK wurde nach Freigabe per ADB installiert (`Success`).
Der Kaltstart für MIP mit `dicom_volume_factor=2` und
`render_scale_percent=25` meldete `Status: ok`. Der Nutzer meldete
für den anschließenden Sichttest mit ausgewählter Serie
`ct-preview` kein Ruckeln. Die verfügbaren
OpenXR-Logs zeigen 72 Hz und 716–721 eingereichte Bilder je
10-Sekunden-Fenster. Das letzte Fenster meldete null vorhergesagte
Lücken. Im verfügbaren Logausschnitt fehlt die Importbestätigung.
Die Framewerte können daher noch keinem geladenen CT zugeordnet werden.
Der anschließende Kaltstart mit Transferfunktion und denselben
Reduktionsparametern meldete `Status: ok`. Der Nutzer meldete danach,
dass nur die schematischen Bilder sichtbar waren und keine Gefäße.
Damit ist die anatomische Darstellung in der immersiven App in keinem
der beiden Läufe bestätigt. ADB zählte 1482 Dateien im Quest-Ordner.
Der separat getestete Offscreen-Import belegt die Lesbarkeit der
Serie durch DCMTK. Für den immersiven Lauf fehlen Nachweise vom
Dateidialog bis zum Austausch der GPU-Textur.

Der Diagnosebuild ergänzt beim Picker, Staging, Dekodieren und Upload
technische Statusmeldungen. In der Szene bleibt der dargestellte
Datentyp sichtbar (`SYNTHETIC PHANTOM` oder `DICOM CT LOADED`).
Auch Fehlerphasen werden angezeigt. Host-Tests 3/3 ohne und 7/7 mit
DCMTK bestanden. Die geprüfte ARM64-APK liegt unter
`build/ct-trial/app-ct-diagnostics.apk`. Der erneute Quest-Lauf steht aus.

### CT-Viewer · Start ohne Phantom

Die reguläre XR-Szene startet ohne CT-Volumen und meldet
`NO DICOM LOADED` sowie `PRESS A TO LOAD DICOM`. Erst nach
erfolgreichem DICOM-Upload erscheint `DICOM CT LOADED` mit MPR.
Der eingebaute Phantom-Generator und sein `baseline_500mib`-Startpfad
sind aus dem Viewer entfernt. Der explizite Stereo-Test und synthetische
Host-Importfixtures bleiben für Regressionstests verfügbar.

Host 3/3 ohne und 7/7 mit DCMTK bestanden. Offscreen-NDK-Build und
vollständiger Android-Debug-Build bestanden. Die signierte und geprüfte
APK `0.3.0-ct-viewer` liegt unter `build/ct-trial/app-ct-viewer.apk`.
Nach Freigabe wurde die APK auf der Quest installiert (`Success`).
Der Kaltstart im MIP-Modus mit Volumenfaktor 2 und 25 % Renderauflösung
meldete `Status: ok`. Die Sichtprüfung und der bestätigte DICOM-Upload
stehen aus.

Beim ersten Import im Viewer bestätigte der Quest-Log die Auswahl,
das Staging aller 1482 Dateien, gültige Geometrie und die vollständige
Dekodierung. Nach rund 41 s ab der Ordnerbestätigung standen
256 × 256 × 741 Voxel für den Upload bereit. Android hatte die
XR-Sitzung schon während der Dekodierung pausiert. Im Log steht
der Auftrag in der Warteschlange. Upload und Bildausgabe bleiben
nach Fortsetzung derselben Sitzung zu prüfen.

Nach Fortsetzung derselben Sitzung bestätigte der Nutzer, dass das
importierte CT im Headset sichtbar war. Der Quest-Log zeigt
Passthrough-Stereoframes bei 72 Hz. In einem 10-Sekunden-Fenster
wurden 712 Frames eingereicht (GPU-Mittel 6,62 ms, Maximum 11,53 ms,
zehn vorhergesagte Lücken). Die Bestätigung gilt für den Import und
die Sichtbarkeit. Die Nutzer-Rückmeldung zu den zusätzlichen
Schnittpanels hat ihre Entfernung aus der immersiven Ansicht ausgelöst.

### CT-Viewer · Immersive Ansicht ohne Schnittpanels

Die immersive Ansicht zeichnet das importierte 3D-Volumen horizontal
zentriert und ohne MPR-Panels oder deren Beschriftung. Der separate
Offscreen-Benchmark behält für Vergleiche sein bisheriges Layout.
Der Android-Build und die Signatur- und Paketprüfung sind bestanden.
Die APK liegt unter `build/ct-trial/app-ct-volume-only.apk`.
Nach Freigabe meldete ADB für die Installation `Success` und
für den Kaltstart mit Volumenfaktor 2 bei 25 % Auflösung `Status: ok`.
Der Nutzer bestätigte die Darstellung des importierten CT ohne
Schnittpanels. Der Quest-Log bestätigt den Upload-Start für
256 × 256 × 741 Voxel. Im zweiten 10-Sekunden-Fenster danach
reichte die App bei 72 Hz 717 Bilder ein. GPU-Mittel 8,48 ms,
Maximum 18,97 ms, vier vorhergesagte Frame-Lücken.

### CT-Viewer · Volumen auf virtueller Liege

Der Viewer verwendet standardmäßig die direkte Transferdarstellung.
Bei der ersten gültigen Kopfpose richtet er Liege und Volumen einmal
nach der horizontalen Blickrichtung aus. Die DICOM-Achsen werden
rechtshändig auf die Liege abgebildet. Die Auflage schätzt der Import
aus den ursprünglichen HU-Werten. Falls keine zusammenhängende Referenz
gefunden wird, bleibt die Auflage ausgeblendet. Volumenstrahlen enden
am ersten Schnitt mit dem opaken Quader.

- Host: 4/4 CTests, einschließlich Liegengeometrie, bestanden.
- Android: ARM64-Build, SPIR-V-, Signatur- und APK-Prüfung bestanden.
  APK unter `build/ct-trial/app-ct-table.apk`.
- Quest: Der synthetische Vulkan-Offscreen-Test für die Verdeckung
  bestand für beide Augen (`viewer_table_occlusion=passed eyes=2`).
  Die immersive Prüfung mit der freigegebenen CT-Serie steht aus.

Nach Freigabe Installation per ADB erfolgreich. Kaltstart im
Transfermodus mit Faktor 2 und 25 % Renderauflösung meldete
`Status: ok`. Der Host-Lauf mit DCMTK bestand 8/8 Tests.

Der GPU-Upload für die erste immersive Transferdarstellung war nach
rund 41 s abgeschlossen. Der Nutzer bestätigte, dass die Szene
sichtbar wurde, beanstandete die Platzierung anhand des App-Starts
und bat um eine Ladeanzeige.

### CT-Viewer · Ladeanzeige und Orientierung

Nach jedem erfolgreichen Upload richtet der Viewer die Liege an
der dann gültigen getrackten Kopfpose aus. Die Fußkante liegt
90 cm vor dem Betrachter, die Oberkante etwa 50 cm unter der
Augenhöhe. CT und Liege bleiben danach im LOCAL-Raum bei Maßstab 1:1.

Die Sichtfeldanzeige unterscheidet Staging, Dekodierung,
Volumenreduktion, Upload und Platzierung. Staging und Upload
melden zusätzlich Fortschritt. Ein Richtungspfeil erscheint,
wenn Volumen und Liege vollständig außerhalb beider Augenfrusta
liegen. Er verschwindet, sobald einer der beiden Körper im Blick
eines Auges liegt.

Android-Build, Paket- und Signaturprüfung bestanden. Host-Prüfung
ohne DCMTK 5/5 und mit DCMTK 9/9 einschließlich Lage und Pfeil.
Der NDK-Offscreen-Build bestand ebenfalls. Die APK liegt unter
`build/ct-trial/app-ct-table-guided.apk`. Die immersive Prüfung der
neuen Funktionen steht aus.

Am 30. November 2026 wurde die APK auf der Quest installiert
(`Success`) und im Transfermodus mit Faktor 2 bei 25 % Auflösung
gestartet (`Status: ok`). Der Nutzer bestätigte anschließend,
dass der Build funktioniert. Die Liege erschien ihm weiterhin zu weit
entfernt. Eine manuelle Verschiebung in Richtung Betrachter wurde
als nächster Schritt beauftragt.

### CT-Viewer · Abstand mit dem Controller ändern

Die initiale Fußkante liegt 60 cm vor dem Betrachter. Nach dem
Import zieht der rechte Stick nach unten Liege und CT horizontal
heran. Nach oben schiebt er beide weg. Der Abstand zur nächsten
Kante ist durch die Bedienung zwischen 25 cm und 2,5 m einstellbar.
Loslassen lässt die Szene an ihrer Position im LOCAL-Raum stehen.
Ausrichtung und 1:1-Maßstab bleiben erhalten.

Der Host-Lauf ohne DCMTK bestand 5/5 Tests einschließlich Bewegung
und Anschlag. NDK-Offscreen-Build sowie Android-Build, Paket- und
Signaturprüfung bestanden. Die APK liegt unter
`build/ct-trial/app-ct-table-move.apk`. Die Controller-Eingabe auf
der Quest steht noch zur Prüfung aus.

Ein Start aus der Quest-Bibliothek meldete 100 % Renderauflösung
(1680 × 1760 pro Auge). Der Nutzer berichtete starkes Ruckeln.
Die App wurde per ADB mit 25 % und Faktor 2 neu gestartet.
Der aktualisierte Trial-Build nutzt diese Einstellungen auch ohne
Startparameter. Android-Build, APK- und Signaturprüfung bestanden.
Der aktualisierte Build wurde nach Freigabe installiert (`Success`).
Der ADB-Kaltstart ohne Extras meldete `Status: ok`. Die Bestätigung
der aktiven Auflösung im XR-Log und der Sichttest stehen aus.

Nach dem DICOM-Upload im korrigierten Trial meldete der Nutzer
weniger, weiterhin spürbares Ruckeln. Bei 72 Hz (13,89 ms) reichten
GPU-Mittelwerte der fünf folgenden Messfenster von 12,60 bis
38,86 ms, das Maximum lag bei 49,13 ms. In einem 10-s-Fenster
wurden 249 Bilder eingereicht und 472 Lücken vorhergesagt. Ein
Vergleich mit Transfer, 20 % Renderauflösung und Faktor 4 wurde
per ADB kalt gestartet. Die Gerätewerte dieses Laufs sind offen.

### CT-Viewer · Native Bildauflösung und zwei Sticks

Der Nutzer bezeichnete die bei 20 % gerenderte Ansicht als zu
unscharf und verlangte native Pixelauflösung mit Reduktion nur am
CT-Volumen. Der Trial verwendet deshalb 100 % und Faktor 16.
Rechter Stick verschiebt die Liege seitlich und in der Tiefe,
linker Stick dreht sie um ihre Mitte. Der physische Maßstab bleibt 1:1.

Bei 1680 × 1760 pro Auge und 30 Bildpaaren maß der Quest-Offscreen-
Benchmark mit Transferfunktion in 25 cm seitlicher Nahperspektive
18,39 ms GPU p95 mit Faktor 8 (64 × 64 × 186) und 13,98 ms
mit Faktor 16 (32 × 32 × 93, GPU-Maximum 14,49 ms).
Beide p95-Werte liegen über dem 72-Hz-Budget von 13,89 ms.
Die Teststufe Faktor 16 ist stark vereinfacht und dient zur Prüfung
der Interaktion. Die Gefäßdarstellung und immersive Bildrate
bleiben offen.

Host 5/5 ohne DCMTK, 9/9 mit DCMTK. NDK-Offscreen sowie
Android-APK-, Signatur- und Paketprüfung bestanden.
APK: `build/ct-trial/app-ct-native-controls.apk`.

Nach Freigabe wurde die APK installiert (`Success`) und ohne
Intent-Extras kalt gestartet (`Status: ok`). Der immersive Sichttest
bei nativer Auflösung und die Stick-Bedienung stehen aus.

### CT-Viewer · Lokal vorbereiteter Volumenausschnitt

Das macOS-Werkzeug `ct_roi` exportierte aus der freigegebenen
deidentifizierten Serie einen geometrisch mittigen Ausschnitt mit
138 × 138 × 300 Voxeln auf ungefähr 96 × 96 × 120 mm. HU-Werte,
Voxeldimensionen und Lage der ausgeschnittenen Rasterzellen blieben
beim Export erhalten. Die abgeleiteten DICOM-Dateien wurden lokal
gehalten. Die anatomische Eignung des Ausschnitts als Aorta-ROI ist
noch offen.

Bei 1680 × 1760 Pixeln pro Auge und 60 Offscreen-Bildpaaren im
`viewer-close`-Profil verbrauchte der Transferpass mit Originalvoxeln
25,25 ms GPU p95. Mit Faktor 2 (69 × 69 × 150 Voxel bei etwa
1,39 × 1,39 × 0,80 mm) waren es 3,74 ms GPU p95. Die frühere
Vergleichszahl für das Gesamtvolumen mit Faktor 16 war 13,98 ms.
Die Blickpunkte werden aus der jeweiligen Geometrie erzeugt und
die Werte gelten für die so gemessene Last.

Die Quest-Dateiauswahl enthält die 300 Dateien unter
`Documents/LiverNavXR/ct-roi`. Der installierte Viewer wurde mit
100 % Pixelauflösung, Faktor 2 und Transferfunktion per ADB
kalt gestartet. Der immersive Test steht aus.

Der Nutzer meldete das Erscheinungsbild des Gesamtvolumens und
starkes Ruckeln. Der abrufbare Log zeigt bis zu 327 ms GPU-Zeit,
enthält aber keine Importzeilen mehr. Die Ursache ist daher offen.

Die geprüfte ARM64-APK `build/ct-trial/app-ct-roi-direct.apk`
bietet einen expliziten Trial-Start aus einem festen privaten
App-Ordner. Dort sind 300 Ausschnittdateien bereitgestellt.
Der Trial prüft 138 × 138 × 300 Quellvoxel vor dem Upload und
zeigt bei Faktor 2 `ROI 69X69X150` im Headset. Native Pixelauflösung
bleibt voreingestellt. Installation und Geräteprüfung stehen aus.

Nach Freigabe wurde die ROI-APK per ADB installiert (`Success`).
Der Kaltstart mit `load_staged_roi=true`, Faktor 2 und 100 %
Renderauflösung meldete `Status: ok`. Import und Sichttest stehen
noch zur Bestätigung im aktiven Headset aus.

Der Nutzer bestätigte den automatischen ROI-Sichttest. Die Quest
meldete 72 Hz. In den sechs 10-s-Fenstern von 20 bis 80 s lagen
GPU-Mittelwerte bei 6,75–7,15 ms und Spitzen bei höchstens 11,30 ms.
Fünf dieser Fenster meldeten keine vorhergesagten Lücken. Die
anatomische Eignung des geometrisch mittigen Ausschnitts bleibt
offen. Als nächster Vergleich ist ein am Mac gezielt ausgewählter
Gefäßausschnitt vorgesehen.

### CT-Vorbereitung · Lokale Mac-Ausschnittwahl

Der AppKit-Viewer `ct_roi_ui` lädt eine lokale DICOM-Serie im
Hintergrund. Er bietet drei Schnittebenen, Fensterbreite und -mitte,
Zoom, eine editierbare Voxelbox und DICOM-Export mit dem gemeinsamen
`ct_roi`-Exportpfad. Der Export liest den zugeschnittenen Datensatz
zur Verifikation erneut ein.

Der arm64-Build und 10/10 Host-Tests mit DCMTK bestanden. Die lokale
Bundle-Kopie `build/ct-trial/ct_roi_ui.app` wurde ad hoc signiert und
verifiziert. Die App wurde mit der freigegebenen Serie gestartet und
der Prozess lief. Der interaktive Auswahl- und Exporttest steht aus.

Der interaktive Export wurde vom Nutzer abgeschlossen und per
`ct_roi --describe` geprüft. Der gewählte Ausschnitt enthält
162 × 172 × 944 Voxel in unverändertem Quellabstand. In der
festen Offscreen-Nahansicht bei 1680 × 1760 pro Auge und jeweils
60 Bildpaaren lagen GPU-p95-Zeiten bei 32,09 ms mit Faktor 2
und 4,08 ms mit Faktor 4. Mit Faktor 4 lädt die App
41 × 43 × 236 Voxel mit rund 2,75 × 2,78 × 1,60 mm Abstand.

Die 944 Dateien wurden lokal auf die Quest nach
`Documents/LiverNavXR/ct-roi-auswahl` kopiert. Der Viewer wurde
mit Transferfunktion, 100 % Auflösung und Faktor 4 kalt
gestartet. Die immersive Detail- und Frameprüfung steht aus.

### CT-Viewer · Stick-Zoom und lokaler Hybridpfad

Der linke Stick zoomt vertikal von 0,5× bis 2× und dreht
horizontal. Die Skalierung ist eine sichtbare Darstellungseinstellung
um den gemeinsamen Liegenursprung. Bei neuem CT-Upload startet sie
bei 1×. DICOM-Geometrie und Exportdaten bleiben erhalten. Rechter
Stick, Liege, CT und Richtungspfeil verwenden die Zoompose konsistent.

Host: 5/5 CTests bestanden. Android: ARM64-APK, Signatur und
Paketprüfung bestanden. Lokaler Pfad `build/ct-trial/app-ct-zoom.apk`.
Zum Prüfzeitpunkt erschien keine Quest in ADB. Installation und
Controller-Sichttest stehen aus.

Der erste Hybridtest sieht ein synthetisches gemeinsames Paket
aus Körperoberfläche und HU-Volumen vor. Für die drahtlose
Entwicklungsübertragung ist WLAN-ADB vorgesehen. Die APK bleibt
ohne Netzwerkberechtigung.

### Hybrid-Viewer · Erster synthetischer Build

Der CT-Trial lädt das vom Mac vorbereitete Paket mit
`load_staged_hybrid=true` aus dem festen privaten App-Ordner.
Es enthält ein synthetisches DICOM-Volumen (112 × 88 × 128 Voxel)
und eine zugehörige OBJ-Hülle in LPS-Millimetern. Das 120-mm-Fenster
lässt sich bei gehaltenem rechten Trigger in drei Achsen verschieben.
Die Hülle ist teiltransparent und im aktiven Fenster ausgespart.

Host mit DCMTK 13/13 bestanden. Android-ARM64-Build, APK-Signatur,
Berechtigungsprüfung und SPIR-V-Validierung bestanden.
Die APK liegt unter `build/ct-trial/app-ct-hybrid.apk`, das Paket
unter `build/ct-hybrid`. ADB erkennt die über USB angeschlossene
Quest als `unauthorized`. Installation und Gerätetest stehen aus.

Nach erneuter USB-Debugging-Autorisierung und Freigabe wurde die
Hybrid-APK installiert (`Success`). Das synthetische Paket liegt
im privaten App-Ordner. Der Kaltstart mit `load_staged_hybrid=true`
und 100 % Renderauflösung meldete `Status: ok`. Die immersive
Ausgabe, Bedienung und GPU-Zeit sind noch zu prüfen.

Der Nutzer bestätigte die Funktion des synthetischen Hybridmodus
auf der Quest 3. Das Log belegt `HYBRID 112X88X128` und 72 Hz.
In den fünf vollständigen 10-s-Messfenstern nach dem Upload lag
GPU-Mittel bei 0,74–1,08 ms und die höchste GPU-Zeit bei 10,74 ms.
Vier Fenster meldeten keine vorhergesagten Lücken, eines zwei.

### Hybrid-Viewer: WLAN-Übertragung des 1×-Pakets

Die Quest 3 wurde nach USB-Autorisierung mit `adb tcpip 5555` und
`adb connect` über ihre WLAN-Adresse verbunden. ADB zeigte einen eigenen
WLAN-Transport im Status `device`. Über genau diesen Transport wurde das
synthetische 1×-Paket (2,7 MiB) in das private App-Verzeichnis `no_backup`
kopiert. `sha256sum` auf der Quest und `shasum -a 256` auf dem Mac lieferten
denselben Wert. Dieser Versuch bestätigt die Paketübertragung. Der
visuelle 1×-Test wurde zuvor mit dem per USB bereitgestellten Paket durchgeführt.
Die APK benötigt für den ADB-Transfer keine Netzwerkberechtigung.

### Hybrid-Viewer: feinere synthetische Testdaten

Der Mac erzeugt bei gleicher physischer Größe (336 × 264 × 512 mm)
zusätzlich 224 × 176 × 256 Voxel (2×) und 448 × 352 × 512 Voxel (4×).
Die Hüllengeometrie und die Größe des verschiebbaren VOI bleiben gleich.
15/15 Host-Tests und der separate 4×-Importtest bestanden. Android-ARM64-
Build mit lokalem DCMTK-Quellbaum, APK-Signatur und Paketprüfung ohne
Netzwerkberechtigung bestanden.

Die neue APK wurde nach Freigabe über WLAN installiert. Das 2×-Paket
(rund 20 MiB) kam mit identischer SHA-256-Prüfsumme an. Auf der Quest
wurden 256 DICOM-Dateien entpackt und das Paket aktiviert. Das 1×-Paket
bleibt als `ct-hybrid-1x` erhalten. Der Kaltstart mit 100 %
Augenauflösung meldete `Status: ok`. Die Activity pausierte beim Start.
Der Nutzer bestätigte anschließend, dass die 2×-Darstellung flüssig lief.
Bei 72 Hz (13,89 ms pro Bild) lagen die GPU-Mittelwerte in vier
10-s-Messfenstern bei 0,84–2,56 ms. Die höchste GPU-Zeit betrug
15,37 ms. Die Fenster meldeten zusammen drei vorhergesagte Frame-Lücken.

Das 4×-Paket (155 MiB, 512 DICOM-Dateien) wurde per WLAN übertragen
und vor dem Entpacken per SHA-256 auf Mac und Quest verglichen.
Es ist jetzt als `ct-hybrid` aktiv. Die Vergleichspakete liegen
unter `ct-hybrid-1x` und `ct-hybrid-2x`. Der Kaltstart mit 100 %
Augenauflösung meldete `Status: ok`. Die Activity pausierte unmittelbar
nach dem Start. Nach Aufsetzen des Headsets bestätigte der Nutzer den
positiven visuellen Eindruck. Das Log belegt den vollständigen Import
von 448 × 352 × 512 Voxeln bei 0,75 × 0,75 × 1,0 mm ohne Reduktion.
Die Vulkan-Volumentextur belegte 180 MiB. Bei 72 Hz lagen die
GPU-Mittelwerte in drei 10-s-Fenstern bei 10,45 / 11,90 / 13,29 ms
(Maximum 24,51 ms). Die Fenster meldeten 58 / 42 / 34 vorhergesagte
Frame-Lücken. Der 4×-Lauf überschritt wiederholt das Bildbudget von
13,89 ms. Der zuvor flüssig bestätigte 2×-Lauf bleibt die Referenz.

## 1. Dezember 2026 · Reale CT-Daten im Forschungsviewer

Der lokale Forschungsviewer darf auf macOS und Meta Quest 3 auch reale
CT-Serien verarbeiten, die für die Forschung freigegeben und bereits
anonymisiert wurden. Reale CT-Serien und daraus erzeugte Bilddaten bleiben
lokal. Diese Daten sowie patientenbezogene Angaben dürfen nicht in Codex,
Git, Logs oder Cloud gelangen. Die Quest-App läuft ohne
Netzwerkberechtigung. Experimentelles Tracking, registrierte Überlagerungen
und Eingriffsversuche sind auf Phantome beschränkt. Klinische Nutzung und
Patientenentscheidungen bleiben ausgeschlossen. [Projektregeln](../AGENTS.md) · [Anforderungen](REQUIREMENTS.md) · [Architektur](ARCHITECTURE.md)

Die freigegebene reale CT-Serie ist die Referenz für die weiteren lokalen
Viewer-Sicht- und Leistungstests. Automatisierte Regressionstests verwenden
weiterhin reproduzierbare synthetische Fixtures. Für die erste Messung wurde
der bereits vorbereitete Ausschnitt auf der Quest in den privaten App-Speicher
kopiert und mit der vorhandenen APK, Volumenfaktor 2 und 100 % Augenauflösung
gestartet. Der Import und der Upload wurden abgeschlossen. Bei 72 Hz lagen in
den ersten drei 10-s-Fenstern die GPU-Mittelwerte bei 2,21 / 5,13 / 5,84 ms,
mit einer Spitze von 16,88 ms und insgesamt drei vorhergesagten Frame-Lücken.
Die Messung betrifft den reinen Volumenviewer. Hybridmodus und Originalraster
sind separat zu messen.

Für den Hybridversuch erzeugte `ct_hybrid` auf dem Mac aus derselben
Serie eine grobe LPS-Hülle und ein per Maximum mit Faktor 4 reduziertes
Volumen. Der Export mit neu erzeugter Serien-ID wurde lokal erneut
importiert. Die Prüfung bestätigte die Zugehörigkeit von Hülle und
Volumen sowie alle HU-Werte des exportierten Rasters. Das Paket liegt
im ignorierten lokalen Build-Verzeichnis. Die Quest-App protokolliert
Import- und Uploadstatus sowie Laufzeiten ohne DICOM-Geometriewerte.

Host mit DCMTK: 15/15 Tests bestanden. Android: ARM64-APK gebaut,
Signatur und Paketprüfung ohne Netzwerkberechtigung bestanden.
Quest: APK installiert, Paket in den privaten App-Speicher übertragen
und als aktives Hybridpaket ausgewählt. Kaltstart mit 100 %
Augenauflösung meldete `Status: ok`. Die Activity pausierte zunächst.
Anschließend bestätigte der Nutzer, dass der Hybrid-Viewer auf der Quest
gut funktionierte. In sieben verfügbaren 10-s-Fenstern bei 72 Hz lagen
die GPU-Mittelwerte bei 0,58–2,27 ms und die Spitze bei 3,12 ms. Die
Runtime meldete in diesen Fenstern keine vorhergesagten Frame-Lücken.
Die Fenster wurden ohne protokollierte VOI-Position ausgewertet.
[Lokale Hybrid-Validierung](VALIDATION.md#hybrid-viewer-mit-lokaler-forschungsserie)

Das lokal vorbereitete Faktor-2-Paket verwendet dieselbe Hüllengeometrie
wie der Faktor-4-Lauf. Der erneute Import prüfte die Serienzuordnung und
die HU-Werte des feineren Rasters. Die Host-Tests bestanden 15/15.
Die ARM64-APK mit höherer Dateiobergrenze für lokale Hybridpakete
bestand den Build, die Signatur- und die Paketprüfung.

Die Faktor-2-APK wurde installiert und das verifizierte Paket über WLAN
in den privaten Quest-App-Speicher übertragen und aktiviert. Das
Faktor-4-Paket liegt weiterhin separat im privaten Speicher. Der
Faktor-2-Kaltstart bei 100 % Augenauflösung meldete `Status: ok`.
Der Nutzer bestätigte den positiven visuellen Eindruck. Bei 72 Hz lagen
die GPU-Mittelwerte in drei 10-s-Fenstern bei 6,08 / 9,61 / 3,36 ms,
mit einer Spitze von 12,78 ms. Die Runtime meldete 13 / 3 / 0
vorhergesagte Frame-Lücken. Die VOI-Position wurde nicht erfasst.
Die Läufe mit Faktor 2 und 4 wurden ohne standardisierte Blick- und
VOI-Bewegung gemessen.

Das Hybridpaket im Originalraster wurde nach erfolgreichem Host-Export
mit der neuen APK per WLAN auf der Quest aktiviert. Faktor 2 und Faktor 4
bleiben separat im privaten App-Speicher verfügbar. Der Kaltstart mit
100 % Augenauflösung meldete `Status: ok`. Auf der Quest meldete der
Nutzer stärkeres Ruckeln und den eingeschränkten VOI-Bewegungsbereich.
Die ersten vier 10-s-Fenster bei 72 Hz lagen im GPU-Mittel bei
13,98–20,64 ms gegenüber 13,89 ms Bildbudget. Über fünf Fenster
meldete die Runtime 1.036 vorhergesagte Frame-Lücken und eine
GPU-Spitze von 59,76 ms. Faktor 2 wurde wieder aktiviert und mit
100 % Augenauflösung kalt gestartet. Das Paket im Originalraster bleibt
für Vergleiche separat verfügbar.

Für den Vergleich im ursprünglichen Raster wurde eine geometrisch
mittige Box mit Sollmaßen von 160 × 160 × 200 mm exportiert.
Der erneute Import bestätigte die LPS-Lage und die HU-Werte. Die Hülle
ist geometrisch identisch mit der Hülle aus dem Faktor-4-Lauf.
Das CT-Fenster bewegt sich innerhalb des Ausschnitts.
Host mit DCMTK: 15/15 Tests bestanden. Android: ARM64-Build,
Signatur und Paketprüfung ohne Netzwerkberechtigung bestanden.

### Hybrid-Viewer · WLAN-Wiederholungstest mit Faktor 2

ADB griff ausschließlich über die autorisierte WLAN-Verbindung auf die
Quest 3 zu. Eine kleine synthetische Textdatei lag nach dem Rücktransfer
bytegleich vor. Der Viewer verwendete das bereits auf der Quest
bereitgestellte Faktor-2-Hybridpaket.
Der Kaltstart mit 100 % Augenauflösung meldete `Status: ok`. Der Nutzer
bestätigte den positiven visuellen Eindruck.

Bei 72 Hz lagen die GPU-Mittelwerte in drei 10-s-Fenstern des neu
gestarteten Prozesses bei 4,554 / 6,947 / 0,662 ms. Die höchste GPU-Zeit betrug
16,057 ms. Die Runtime meldete 0 / 3 / 0 vorhergesagte Frame-Lücken.
Blick- und VOI-Bewegung waren für diesen Lauf frei.

Für die Durchsatzmessung streamte der Mac 97 MiB (101.711.872 Byte)
synthetische, nicht komprimierbare Zufallsdaten per WLAN-ADB direkt an
die Standardeingabe von `sha256sum` auf der Quest. Der SHA-256-Wert
stimmte mit dem auf dem Mac überein. Die in ganzen Sekunden erfasste
Laufzeit von 8 s entspricht rund 12 MiB/s inklusive ADB-Shell-Aufwand
und Hashbildung auf der Quest.

### Hybrid-Viewer · VOI mit dem Controller greifen

Beide Touch-Controller können das VOI anvisieren, mit der seitlichen
Grifftaste greifen und an einer neuen Position ablegen. Gelb zeigt den
Zieltreffer, Grün den gehaltenen Griff. Die Bewegung ist auf das geladene
CT-Raster begrenzt. Der rechte Trigger mit Daumensticks bleibt als
alternative Bedienung verfügbar.

Der Host-Lauf bestand 6/6 Tests ohne DCMTK und 15/15 Tests mit lokal
entpacktem DCMTK 3.7.0 und synthetischen DICOM-Paketen.

Der Android-ARM64-Build per `:app:assembleDebug --offline -PwithCtTrial=true`
mit lokal gepatchtem DCMTK 3.7.0 war erfolgreich. `android/verify_apk.py`
bestätigte die Paketprüfung einschließlich der fehlenden
`android.permission.INTERNET`. Der Sichttest der neuen Greifgeste auf der
Quest steht aus.
[Sichtprüfung](VALIDATION.md#synthetischer-hybrid-viewer)

### CT-Viewer · Zielstrahlen, freie Drehung und HU-Preset

Beide Touch-Controller zeigen jetzt einen Zielstrahl. Zwei gehaltene
Grifftasten drehen das CT frei um seine Mitte. Bei einer Drehung relativ
zur Auflage entfallen der Liegenquader und seine Verdeckung. **RESET**
stellt die beim Laden gespeicherte Platzierung, den Zoom 1× und das
anfängliche Hybridfenster wieder her. **VESSELS HU** blendet Voxel bis
einschließlich 150 HU und die Hybrid-Körperhülle aus.

Die Host-Suite bestand 6/6 Tests ohne DCMTK und 15/15 Tests mit DCMTK
3.7.0 und synthetischen DICOM-Paketen.

Der Offline-Build für Android ARM64 war erfolgreich. Paketprüfung und
APK-Signaturprüfung bestanden. `build/ct-trial/app-ct-hybrid-controls.apk`
wurde auf der Quest installiert. Der Kaltstart mit vorbereitetem
Hybridpaket und 100 % Renderauflösung war erfolgreich. Die Sichtprüfung
von Strahlen, Drehung, Schaltflächen und Preset im getragenen Headset
steht aus. [Sichtprüfung](VALIDATION.md#strahlen-freie-drehung-und-hu-preset)

### CT-Viewer · Startplatzierung, Haut und Innenansicht

**RESET** platziert das CT erneut vor der aktuellen Kopfpose und setzt
Zoom, Orientierung, Hybridfenster, Hautanzeige und HU-Modus zurück.
Linkes **X** mit rechtem Daumenstick hebt oder senkt CT und Liege. Die
Translation kann durch die Kopfposition führen. **HAUT AN/AUS** schaltet
die Hybrid-Hülle unabhängig vom CT. Wenn sie aktiviert ist, verblasst sie
bei Annäherung und verschwindet innerhalb des Körpermodells für beide Augen.
Linkes **Y** wechselt durch drei HU-Fenster und zurück zur Startdarstellung.

Die Host-Suite bestand 6/6 Tests ohne DCMTK und 15/15 Tests mit DCMTK
3.7.0 und synthetischen DICOM-Paketen.

Der Offline-Build für Android ARM64, die Paketprüfung ohne Internetberechtigung,
die APK-Signaturprüfung und der Build des NDK-Offscreen-Werkzeugs waren
erfolgreich. `build/ct-trial/app-ct-hybrid-inside.apk` wurde auf der Quest
installiert und mit `load_staged_hybrid=true` bei 100 % Renderauflösung
gestartet. ADB meldete Erfolg für Installation und Start. Die Bedienung,
HU-Fenster und Innenansicht im getragenen Headset sind noch zu prüfen.
[Sichtprüfung](VALIDATION.md#strahlen-freie-drehung-und-hu-preset)

### CT-Viewer · VOI ONLY und SOLID 300+ HU

Der Hybrid-Viewer stellt mit **VOI ONLY** den gewählten Ausschnitt frontal
und aufrecht bei 1,5× dar. Linkes **Y** bietet zusätzlich **SOLID 300+ HU**
mit schattierter, deckender Darstellung am ersten Schwellentreffer.

- Host mit DCMTK und synthetischen Testdaten: 15/15 CTests bestanden.
  Die neuen Prüfungen decken Button-Treffer, unveränderte Auswahl, aufrechte
  Orientierung, Skalierung und Abstand bei geneigter und gedrehter Kopfpose ab.
- Android ARM64: Offline-Build, APK-Prüfung und Signaturprüfung bestanden.
  APK: `build/ct-trial/app-ct-hybrid-voi-only.apk`.
  SHA-256: `fab5cd2efe375846e2f7a2a33ad7a53503ae9f382f4d715dbd8e944cb3168a46`.
- Die Shader-Validierung und der Build des ARM64-Offscreen-Tests
  `ct_offscreen --verify-solid-vessels <shader-dir>` waren erfolgreich.
  GPU-Schwellenprüfung und Sichtprüfung auf der Quest stehen aus.
- Quest 3: Installation per USB-ADB erfolgreich. Der Kaltstart mit
  `load_staged_hybrid=true` und `render_scale_percent=100` meldete `Status: ok`.

### CT-Viewer · Controller-Auswahl und direktes Rücksetzen

Nach der Rückmeldung, dass CT und Bewegung sichtbar waren, die Controller
aber keine Schaltfläche auswählten, wurde die OpenXR-Bindungsauswahl
überarbeitet. Eine abgelehnte Bindung konnte im bisherigen Startpfad
alle Ziel- und Triggerbindungen entfernen. Die Wiederholungsversuche
übernehmen jetzt jede akzeptierte Bindung einzeln und protokollieren
Ablehnungen. Rechtes **B** platziert das CT auch ohne Zielstrahl vor der
aktuellen Kopfpose. Die linke Menütaste löst ebenfalls **B RESET** aus,
wenn OpenXR sie an die App liefert.
[Sichtprüfung](VALIDATION.md#strahlen-freie-drehung-und-hu-preset)

- Host ohne DCMTK: 6/6 CTests bestanden. Mit DCMTK 3.7.0 und synthetischen
  Testdaten: 15/15 CTests bestanden.
- Android ARM64: Offline-Build, Paketprüfung, Signaturprüfung und Build
  des Offscreen-Werkzeugs erfolgreich.
  APK: `build/ct-trial/app-ct-hybrid-controller-fix.apk`.
  SHA-256: `f17d91ea90499b9c5981f91bcaeaa1a229d02a011562f69d60e9dfe2a2780234`.
- Quest 3: USB-Installation meldete `Success`. Der Hybrid-Kaltstart
  meldete `Status: ok` nach 287 ms. Die Bestätigung der Controller-Aktionen
  und der Sichttest im getragenen Headset stehen aus.

### CT-Viewer · Aufrechte VOI-Platzierung und SOFT 300+ HU

**VOI ONLY** platziert das gewählte Rasterfenster aufrecht bei 1,5× auf
Augenhöhe. Die vorderste Begrenzung der VOI-Box liegt in horizontaler
Blickrichtung 30 cm vor der Kopfposition. Die Schaltfläche schaltet die
Haut aus. Der VOI-Rahmen und die regulären Steuerungen bleiben bedienbar.
**SOFT 300+ HU** blendet Deckkraft oberhalb 300 HU allmählich ein und
nutzt einen HU-Farbverlauf mit Schattierung.
[Sichtprüfung](VALIDATION.md#quest-sichtprüfung-für-voi-only-und-soft-300-hu)

- Host ohne DCMTK: 6/6 CTests bestanden. Mit DCMTK 3.7.0 und
  synthetischen Testdaten: 15/15 CTests bestanden.
- Android ARM64: Offline-Build, Paketprüfung, Signaturprüfung,
  Offscreen-Build und SPIR-V-Validierung bestanden.
  APK: `build/ct-trial/app-ct-hybrid-voi-shortcut-soft-vessels.apk`.
  SHA-256: `772780525c5e14470520aef0790369b40fe58a01df174bc28db93472e8d77fc9`.
- Quest 3: USB-Installation erfolgreich. Der Hybrid-Kaltstart bei voller
  Renderauflösung meldete `Status: ok` nach 277 ms.
- GPU-Offscreen-Prüfung und Sichtprüfung im Headset stehen aus.

### Glatte CT-Hülle, HUD und Leerlauf

Der Mac erzeugt eine geschlossene Hülle aus geglätteten konvexen Konturen
der größten zusammenhängenden Geweberegion über −200 HU. Das überbrückt
auch Luftkammern, die bis zum Rand des CT-Rasters reichen. Größere äußere
Einbuchtungen können ebenfalls überbrückt werden. Ein in der Stichprobe
mit dem Körper verbundener Tisch kann die Silhouette beeinflussen.
`ct_hybrid --refresh-envelope <Quellserie> <Hybridpaket> <Faktor>` prüft
Serienzuordnung, Geometrie und HU vor dem Austausch von `envelope.obj`.
Die DICOM-Dateien bleiben bytegleich.

Rechter Stick-Klick schaltet das 3D-HUD samt Trefferflächen um. Wenn die
OpenXR-Runtime Abwesenheit meldet, pausiert der Viewer Eingaben und
Bildausgabe bis zur Rückkehr. Den Geräteschlaf steuert Quest Auto Sleep.
Der [Handsteuerungsentwurf](HAND_CONTROLS.md) beschreibt eine spätere
Bedienung ohne Controller.

- Host ohne DCMTK: 6/6 CTests. Mit DCMTK und synthetischen Daten: 16/16 CTests.
- Android ARM64: Offline-Build, Paket- und Signaturprüfung bestanden.
  APK: `build/ct-trial/app-ct-hybrid-hud-sleep.apk`.
- Die glatte Hülle wurde in einer lokalen Kopie des Faktor-2-Pakets
  erzeugt. Serienzuordnung, Geometrie und HU wurden geprüft. Der
  Dateivergleich bestätigte bytegleiche DICOM-Dateien.
- Quest 3: USB-Installation erfolgreich. Die aktive Hülle wurde mit der
  erwarteten Faktor-2-Hülle abgeglichen und nach Prüfung der Übertragung
  ausgetauscht. Die vorherige Hülle liegt im privaten App-Speicher.
  Der Hybrid-Kaltstart bei voller Renderauflösung meldete `Status: ok`.
- Quest-Sichtprüfung, HUD-Umschaltung und Absetzen/Wiederaufsetzen stehen aus.
  [Validierung](VALIDATION.md#glatte-hülle-hud-und-quest-leerlauf)

Der [Umstiegsplan](ROADMAP.md#geplanter-umstieg-auf-den-mac-als-steuerungsrechner)
beschreibt die schrittweise Verlagerung der DICOM-Verarbeitung auf den Mac.
Der aktuelle Import auf der Quest bleibt verfügbar.

## 2. Dezember 2026 · API-37-Testbuild des CT-Viewers

### Build mit dem regulären Android-SDK auf dem Mac

- **Android-Build:** Nach dem Entfernen von Plattform 34 enthielt das
  reguläre SDK ausschließlich `platforms/android-37.0`. Der Offline-Build
  mit OpenJDK 17.0.21.1 (ARM64), Gradle 9.3.1 und AGP 9.1.1 führte
  alle 39 Aufgaben in 28 Sekunden aus. Build-Cache und SDK-Download
  waren deaktiviert. DICOM-Import und CT-Trial waren aktiviert. Die
  Warnung zum SDK-Metadatenformat (XML-Version 4, Parser bis Version 3)
  erschien erneut.
- **APK-Prüfung:** `build/ct-trial/app-ct-api37-mac-sdk.apk` hat
  9.790.175 Byte. SHA-256:
  `b3d39b663876751bde8830ee68b8a527dfb4eb9857ba11aef92d1ea3b134663d`.
  Paket- und Signaturprüfung (APK Signature Scheme v2) waren erfolgreich.
  Bestätigt wurden `0.3.0-ct-viewer`, ARM64, OpenXR-Loader, Shader,
  immersiver Launcher, lokale Ordnerauswahl, fehlende Internetberechtigung
  sowie `compileSdk 37`, `minSdk 32` und `targetSdk 34`.
- **Quest 3 (Geräte-API 34):** Die USB-Installation meldete `Success`.
  Der Kaltstart mit vorbereitetem Hybridpaket bei 100 Prozent der
  empfohlenen Renderauflösung meldete `Status: ok` nach 296 ms.
  Die stereoskopische Sichtprüfung im Headset steht aus.

### Vorheriger isolierter Build

- **Android-Build:** Ein frischer Build mit OpenJDK 17.0.21.1 (ARM64),
  Gradle 9.3.1, AGP 9.1.1, Build Tools 36.0.0, NDK 27.0.12077973 und
  CMake 3.22.1 führte 39 Aufgaben in 1:01 Minuten aus. Der Build-Cache
  war deaktiviert. Gradle verwendete
  `platforms/android-37.0/android.jar` und `glslc` aus dem gepinnten NDK.
  Das Test-SDK enthielt nach dem Build ausschließlich Plattform 37.0.
  AGP meldete eine Warnung zum SDK-Metadatenformat (XML-Version 4,
  Parser unterstützt bis Version 3).
- **APK-Prüfung:** `build/ct-trial/app-ct-api37.apk` hat 9.790.175 Byte.
  SHA-256: `dce4481b37f7542672114d3a88cec1e05995148f6d88ad5ed53a1fd8ad28415a`.
  Die Signaturprüfung bestätigte APK Signature Scheme v2. Der APK-Prüfer
  bestätigte ARM64-ELF, OpenXR-Loader, sechs SPIR-V-Assets, immersiven
  Launcher, Broker- und Dateidialog-Abfragen sowie das Fehlen der
  Internetberechtigung. Das APK meldete `0.3.0-ct-viewer`,
  `compileSdk 37`, `minSdk 32` und `targetSdk 34`. Die native
  Konfiguration bestätigte CT-Trial und DICOM-Import.

### Isolierten Android-Build reproduzieren

Vom Projektstamm aus ausführen. Die [Android-Anleitung](../android/README.md)
nennt die benötigten SDK-Pakete und die Java-Konfiguration. Der Test
verwendet DCMTK 3.7.0 aus einem bereits entpackten lokalen Quellbaum.
Beim isolierten Test war Plattform 34 im regulären SDK noch installiert.

```bash
export JAVA_HOME="$(brew --prefix openjdk@17)/libexec/openjdk.jdk/Contents/Home"
installed_sdk="$HOME/Library/Android/sdk"
dcmtk_source="$PWD/build/voi-grab-deps/dcmtk-3.7.0"
test_root=$(mktemp -d /tmp/livernavxr-api37.XXXXXX)
test_sdk="$test_root/sdk"
test_project="$test_root/source/android"
mkdir -p "$test_root/source" "$test_sdk/platforms" "$test_sdk/build-tools" \
  "$test_sdk/ndk" "$test_sdk/cmake"
git ls-files -z android native shaders | tar -c --null -T - -f - | \
  tar -xf - -C "$test_root/source"
for package in platforms/android-37.0 build-tools/36.0.0 ndk/27.0.12077973 \
  cmake/3.22.1 licenses platform-tools cmdline-tools; do
  ln -s "$installed_sdk/$package" "$test_sdk/$package"
done
printf 'sdk.dir=%s\nglslc.dir=%s\n' "$test_sdk" \
  "$test_sdk/ndk/27.0.12077973/shader-tools/darwin-x86_64" \
  > "$test_project/local.properties"
env -u ANDROID_SDK_ROOT ANDROID_HOME="$test_sdk" GRADLE_USER_HOME="$test_root/gradle-user-home" \
  "$test_project/gradlew" --project-dir "$test_project" --no-daemon --no-build-cache \
  --console=plain --info -Pandroid.builder.sdkDownload=false :app:assembleDebug \
  -PwithCtTrial=true -PdcmtkSourceDir="$dcmtk_source" > "$test_root/gradle.log" 2>&1
rg 'platforms/android-37\.0/android\.jar|BUILD SUCCESSFUL' "$test_root/gradle.log"
ls -1 "$test_sdk/platforms"
test ! -e "$test_sdk/platforms/android-34"
apk="$test_project/app/build/outputs/apk/debug/app-debug.apk"
apkanalyzer="$test_sdk/cmdline-tools/latest/bin/apkanalyzer"
"$test_sdk/build-tools/36.0.0/apksigner" verify --verbose "$apk"
python3 android/verify_apk.py "$apk" --apkanalyzer "$apkanalyzer"
"$test_sdk/build-tools/36.0.0/aapt2" dump badging "$apk" | rg '^package:|^native-code:'
"$apkanalyzer" manifest min-sdk "$apk"
"$apkanalyzer" manifest target-sdk "$apk"
```

## M3 · Handsteuerung für Quest 3 am 2. Dezember 2026

Der Viewer unterstützt Strahl und Pinch mit beiden Händen für den DICOM-Import
und die HUD-Bedienung. VOI-Zug, Zweihanddrehung, Einhand-Drehschritte,
Szenenversatz, Zoom und das erneute Öffnen des HUD sind in der
[Bedienungsanleitung](HAND_CONTROLS.md) beschrieben.

- **Host:** `cmake --build build/voi-grab-host -j 8` und
  `ctest --test-dir build/voi-grab-host --output-on-failure -j 8` liefen
  erfolgreich. 17/17 Tests bestanden, einschließlich Hand-HUD-Treffern,
  einmaliger Pinch-Auslösung, VOI-Rastergrenze, Poseverlust im Griff,
  Zweihanddrehung, Szenenversatz und HUD-Wiedereinblendung mit synthetischen Posen.
- **Android:** Der abschließende SDK-37-Build und die APK-Prüfung waren
  erfolgreich. `build/ct-trial/app-ct-hands.apk` enthält den nativen
  ARM64-Build, eine v2-Signatur und die Handtracking-Deklarationen. Das
  APK hat keine Internetberechtigung. SHA-256
  `b7439b5613593037cc7ac1ad9abd55f796dec192a990d0afc19943c12048d911`.
- **Quest 3:** Die USB-Installation des APK meldete `Success`. Android
  bestätigte den Kaltstart mit vorbereitetem Hybridpaket bei 100 Prozent
  Renderauflösung (`Status: ok`, 282 ms). Die Bedienabnahme mit getragenem
  Headset steht aus. Die vorgesehenen Prüffälle stehen in der
  [Bedienungsanleitung](HAND_CONTROLS.md).

### Erweiterte Handgesten

Die offene linke Hand zeigt nach 350 ms das Handgelenk-Menü. Der rechte
Zeigefinger-Pinch wählt Einträge. Weitere Finger wählen HU-Presets direkt.
Der Zweihandgriff dreht, verschiebt und zoomt anhand der Handposen. Die
[Bedienungsanleitung](HAND_CONTROLS.md) beschreibt alle Belegungen.

- **Host:** 17/17 CTests bestanden, einschließlich der erweiterten Tests
  für Handgelenk-Menü, Preset-Pinches und Zweihandbewegung.
- **Android:** Offline-Build mit SDK 37 erfolgreich. ARM64, APK-Signatur
  v2 und fehlende Internetberechtigung geprüft. Testpaket
  `build/ct-trial/app-ct-advanced-hands.apk`, SHA-256
  `1ee4c6b94eb42726f366cce5670e55b191581071839358d3522847c380894965`.
- **Quest 3:** USB-Installation erfolgreich. Android bestätigte den Kaltstart
  mit dem lokalen Hybridpaket bei 100 Prozent Renderauflösung (`Status: ok`,
  271 ms). Der Nutzer bewertete die Handsteuerung im Headset insgesamt positiv.
  Ergebnisse zu einzelnen Gesten wurden bei diesem Test nicht erfasst.

## M3 · Lokales CT-Paket vom Mac

Der Mac-Export `ct_package` erzeugt `.lvrct`-Pakete aus einer strikt
validierten lokalen CT-Serie. Der Paketpfad unterstützt einen halb offenen
Voxel-ROI, die native Auflösung oder Maximum-Reduktion und die optionale
Körperhülle der vollständigen Serie. Der [Formataufbau](ARCHITECTURE.md#lokales-ct-paket-vom-mac)
beschreibt die Felder und die CRC-32-Prüfung.

- **Host.** Mit DCMTK bestanden 19/19 CTests. Der Exporttest prüft an einer
  synthetischen Serie das Float32-Vorschauraster, die unveränderten HU des
  nativen Ausschnitts, Maximum-Bins, die Hüllenlage, Ablehnung ungültiger
  DICOM-Geometrie und beschädigter Pakete. Der eigenständige Paketleser
  bestand den Rundlauf einschließlich signierter HU und Hüllenkoordinaten.
  Mit `LIVERNAV_ENABLE_DICOM=OFF` bestanden 8/8 CTests.
- **Android.** Die ARM64-Builds mit Android-SDK 37 bestanden mit und ohne
  DCMTK. Die APK mit DICOM-Import liegt unter
  `build/ct-trial/app-ct-companion.apk`. APK-Signatur v2 und das Manifest
  ohne Internetberechtigung sind geprüft.
- **MLX_DCM.** Der Produktionsbuild und der Import mit Metal im lokalen
  Forschungsprofil waren erfolgreich. Der Test der Übergabe verwendete
  den tatsächlichen Mac-Exporter und simuliertes ADB.
- **Quest 3.** Geräteprüfungen für USB, WLAN, Offline-Kaltstart,
  Wiederherstellung, stereoskopische Darstellung und Leistung stehen aus.

MLX_DCM im Nachbarrepository mit `./start.sh` starten und die übliche
Oberfläche unter `http://127.0.0.1:5173` öffnen. **An Quest senden**
befindet sich in der vorhandenen 3D-Ansicht. Der separate Forschungsstarter
und die Abfrage zur Datenkategorie wurden entfernt. Der Standardstart ist
lokal gebunden. Im expliziten LAN-Betrieb ist der Quest-Export deaktiviert.

Der Produktionsbuild und der synthetische Test über den normalen
MLX_DCM-Upload bestanden. Zwei Anfragen mit 100 und 20 Schichten lieferten
vollständige 120 Schichten im Viewer und in der Quest-Paketvorschau.
Der Test bestätigte auch, dass die Quest-Route einen fremden Origin ablehnt.

Der paketbasierte Companion-Build ohne DICOM-Dateiauswahl
(`build/ct-trial/app-ct-companion-package-only.apk`) wurde per USB auf der
Quest 3 installiert. Android bestätigte den Kaltstart mit `Status: ok`
(326 ms). Die normale MLX_DCM-API übertrug eine synthetische Serie mit
120 Schichten und Faktor 2 per USB und bestätigte die Prüfsumme auf dem
Gerät. Das synthetische Paket wurde nach der Übertragungsprüfung vor der
Aktivierung entfernt. Die Bedienoberfläche des Quest-Dialogs ist englisch.
**Send** lässt sich direkt auslösen und wählt bei genau einer autorisierten
Quest dieses Gerät voraus. Die Paketvorschau ist optional. Ein zweiter Test
übertrug einen synthetischen Ausschnitt ohne vorherige Vorschau und
bestätigte die SHA-256-Prüfsumme auf der Quest.

### Fractional HU in Quest packages

The Mac exporter preserves fractional and out-of-range HU when the series
shares one positive rescale. The version 2 package keeps 16-bit texels and
stores the exact rational rescale separately. The Quest uses physical HU for
display and exact stored-sample bounds for preset thresholds. Integral
volumes still use version 1 when possible.

- Host: 19/19 tests passed, including synthetic export with fractional HU.
- Android: SDK 37 ARM64 package-only build and APK signature verification
  passed. `build/ct-trial/app-ct-companion-affine-hu.apk` was installed.
- Quest USB: a synthetic version 2 package transferred with matching SHA-256
  and was removed before activation. In-headset rendering is unverified.
