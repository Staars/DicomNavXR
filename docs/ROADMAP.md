# Implementierungsplan

Der [geprüfte Ausgangsstand](STATUS.md) ist dokumentiert. Meilenstein 1 ist zur Implementierung freigegeben. Danach Zwischenbericht und Abnahme, bevor Volumenrendering beginnt.

## M1 · Native Quest-App mit Stereo-Testszene

| Arbeitspaket | Umsetzung und Abnahme |
| --- | --- |
| 1. Toolchain und APK | SDK-Pfad klären und kompatible Toolchain pinnen. Der Build pinnt AGP 8.9.2, Gradle 8.11.1, NDK 27.0.12077973 und die Android-SDK-Werte 32/34/34 für minSdk, targetSdk und compileSdk. Als Build-JDK ist Version 17 vorgesehen. NDK, SDK und die gewählte CMake-Version lokal und im dokumentierten Build verifizieren. Gradle-Wrapper mit Prüfsumme und CMake-NDK-Projekt für `arm64-v8a` erstellen. Debug-APK reproduzierbar bauen und ABI und OpenXR-Loader in der APK prüfen. Im zusammengeführten Manifest den Launcher-Einstieg mit `com.oculus.intent.category.VR`, die Zuordnung zwischen NativeActivity und enthaltener Bibliothek, die Runtime- und Broker-Abfragen des gewählten Loaders sowie das Fehlen von `android.permission.INTERNET` prüfen. |
| 2. OpenXR und Vulkan | Android-Lifecycle mit NativeActivity untersuchen und bei Bedarf eine kleine Android-Brücke ergänzen. Android-Loader vor der Instanzerstellung initialisieren und die erforderliche Android-Instanzkonfiguration anhand des gepinnten Loaders prüfen. Extensions und Vulkan-Anforderungen abfragen und die Grafikbindung über `XR_KHR_vulkan_enable2` herstellen. Referenzraum, Stereo-View-Konfiguration und Swapchains aus Runtime-Angaben erzeugen. Bei fehlenden Pflichtfunktionen oder einem Startfehler eine verständliche Diagnose für den Nutzer anzeigen und technische Details protokollieren. |
| 3. Stereo-Testgeometrie | Asymmetrische 3D-Geometrie pro Auge mit dessen Pose und Projektionsdaten zeichnen. Frame-Loop mit `xrWaitFrame`, `xrBeginFrame`, `xrEndFrame` und synchronisierter Swapchain-Nutzung. `shouldRender`, ungültige Views, Session-Wechsel und Ressourcenabbau behandeln. Als Einstieg je Auge rendern und Multiview später anhand gemessener Kosten bewerten. |
| 4. Optionales Passthrough | `XR_FB_passthrough` und Systemunterstützung abfragen. Auf Quest `XR_ENVIRONMENT_BLEND_MODE_OPAQUE` nach Runtime-Abfrage verwenden. Die Transparenz für den Passthrough-Untergrund über das Quellalpha der Projektionsschicht steuern. Bei fehlender Unterstützung, Initialisierungsfehler oder einem gemeldeten Laufzeitfehler mit nicht verfügbarem Passthrough zur opaken Stereoszene wechseln und die Ursache protokollieren. Einen expliziten Testschalter für den opaken Pfad vorsehen. |
| 5. Verifikation | Host-CTest und Android-Build separat protokollieren. Build- und ADB-Befehle mit tatsächlichen Paket- und Activity-Namen dokumentieren. Nach gesonderter Installationsfreigabe auf Quest 3 den immersiven Kaltstart über den Launcher bis zum ersten sichtbaren Stereoframe, den sichtbaren Forschungsstatus, Stereo-Parallaxe und Blickbewegung, Hintergrund/Vordergrund, Beenden und Neustart sowie Passthrough und den per Testschalter erzwungenen VR-Fallback prüfen. Einen Passthrough-Ausfall nach erfolgreichem Start durch ein reproduzierbares Laufzeitereignis oder gezielte Fehlersimulation prüfen und die Testart protokollieren. Horizon-OS-Version, Runtime, Extensions und bereinigte Logs erfassen. M1-Geräteabnahme setzt tatsächlich durchgeführte Quest-Tests voraus. |

### Quellen und Entscheidungen für M1

- Gradle/AGP und NDK anhand der offiziellen Kompatibilitätstabelle auswählen. Vor dem ersten Build sämtliche Pins einschließlich OpenXR-Loader und Shader-Compiler mit Quellen und Lizenzen festhalten. [Android Gradle Plugin 8.9](https://developer.android.com/build/releases/agp-8-9-0-release-notes)
- Khronos `hello_xr` als Referenz für Android-Lader, Grafikbindung und Frame-Lifecycle verwenden. Meta `XrPassthrough` für Layer und Runtime-Verhalten heranziehen. Manifest und Runtime-Erkennung anhand der Meta-Vorgaben und der Khronos-Loaderdokumentation prüfen. Installierte Horizon-OS-Version und Extensions bleiben bis zur Geräteprüfung offen. [Khronos OpenXR SDK Source](https://github.com/KhronosGroup/OpenXR-SDK-Source) · [Meta OpenXR Support](https://developers.meta.com/vr/documentation/native/android/mobile-openxr/) · [Meta OpenXR Samples](https://developers.meta.com/vr/documentation/native/native-openxr-sdk-sample/) · [Meta-Manifestvorgaben](https://developers.meta.com/vr/documentation/native/android/mobile-native-manifest/) · [Khronos-Loaderdokumentation](https://github.com/KhronosGroup/OpenXR-SDK-Source/blob/main/specification/loader/runtime.adoc) · [OpenXR-Spezifikation](https://registry.khronos.org/OpenXR/specs/1.1/html/xrspec.html)

### Geplanter Toolchain-Test · Android 17 (API 37.0)

Ziel ist ein reproduzierbarer Quest-Build mit der bereits installierten SDK-Plattform 37.0. Damit ließen sich auf diesem Mac rund 126 MiB durch Entfernen der Plattform 34 freigeben. Der Versuch beginnt mit `compileSdk 37`, `minSdk 32` und `targetSdk 34`. Die beiden letzten Werte steuern Gerätekompatibilität und Laufzeitverhalten und erfordern beim Bauen mit API 37 keine separat installierte Plattform 34. Eine spätere Anhebung auf `targetSdk 37` bekommt einen eigenen Verhaltenstest. [Android-17-SDK einrichten](https://developer.android.com/about/versions/17/setup-sdk)

1. Für den Versuch AGP 9.1.1, Gradle-Wrapper 9.3.1 mit Prüfsumme, Build Tools 36.0.0 und JDK 17 verwenden. Lokal sind Build Tools 35.0.0 und 36.0.0 vorhanden. NDK 27.0.12077973 und CMake 3.22.1 weiter pinnen. Für die Vulkan-Shader den Pfad zum Shader-Compiler mit `glslc.dir` in den lokalen Build-Einstellungen angeben. [API-/AGP-Kompatibilität](https://developer.android.com/build/releases/about-agp) · [AGP 9.1.1](https://developer.android.com/build/releases/agp-9-1-0-release-notes) · [Shader-Konfiguration ab AGP 9](https://developer.android.com/build/releases/agp-9-0-0-release-notes)
2. In einem separaten SDK-Verzeichnis als einzige Plattform das installierte Paket `platforms;android-37.0` bereitstellen. Den Viewer mit `:app:assembleDebug -PwithCtTrial=true` aus einem frischen Build-Verzeichnis ohne Build-Cache bauen. Prüfen, dass Gradle für `compileSdk 37` tatsächlich `platforms/android-37.0/android.jar` verwendet und auch nach dem Build kein `platforms/android-34` im Test-SDK liegt.
3. In der APK Signatur, `arm64-v8a`-Bibliotheken mit OpenXR-Loader, kompilierte Shader sowie im Manifest minSdk 32, targetSdk 34, VR-Launcher und fehlende Internetberechtigung prüfen. Auf der Quest 3 den immersiven Kaltstart bis zum ersten Stereobild und die Darstellung eines synthetischen Phantoms testen. Horizon-OS-Version und Ergebnis festhalten. Host-CTest, Android-Build und Quest-Test getrennt ausweisen.
4. Nach erfolgreicher Abnahme Build-Anleitung und Toolchain-Pins aktualisieren. Prüfen, ob andere lokale Projekte die Plattform 34 benötigen. Nur bei entfallenem Bedarf das Paket `platforms;android-34` über den SDK-Manager entfernen und den tatsächlich freigegebenen Speicher erfassen.

## M2 · Synthetisches CT und GPU-Baseline

Deterministisches 16-Bit-Phantom als 3D-Textur, GPU-Ray-Casting und orthogonale MPR umsetzen. Voxelauswahl, Maßstab und Projektionen gegen unabhängige Referenzbilder prüfen. Formatunterstützung, Texturdimensionen und GPU-Speicher auf der Quest ermitteln. CPU-/GPU-Zeiten, ausgelassene Frames und thermischen Verlauf für 512 × 512 × 1000 Voxel messen. 500 MiB sind reine Voxeldaten. 90 Hz entsprechen rund 11,1 ms pro Frame als Messziel.

## M3 · DICOM, Transferfunktion und Clipping

DCMTK für Android evaluieren, pinnen und lizenzieren. Dateiauswahl über das Storage Access Framework auf lokale Quellen begrenzen. Cloudbasierte und nicht als lokal verifizierbare Quellen vor dem Öffnen ablehnen. Abnahme mit erfolgreichem Offline-Import und einem abgelehnten Cloud-Provider. Synthetische DICOM-Serien für Rescale Slope/Intercept, Reihenfolge, Orientierung, Schichtabstand und fehlende oder inkonsistente Geometrie verwenden. DICOM-LPS in Millimetern und XR in Metern typisieren. Irreguläre Geometrie mit Diagnose ablehnen, bis ein expliziter Resampling-Pfad validiert ist. HU-Treue, 1:1-Skalierung, Transferfunktion und Clipping gegen Referenzdaten abnehmen. Performance-Varianten wie Early Termination, Min/Max-Bricks und Multiview gegen dieselbe Baseline messen. [Android Storage Access Framework](https://developer.android.com/guide/topics/providers/document-provider)

## Vorrang vor M4 · Renderleistung importierter CT-Volumen

Ein reproduzierbares synthetisches 512 × 512 × 1000-DICOM-Volumen
mit M2 vergleichbarer Geometrie erzeugen. Import, GPU-Upload und
Renderkosten getrennt erfassen. MIP, Transferfunktion und Clipping
bei identischer Ansichtsgeometrie vergleichen. Ohne getragenes Headset
kann ein Offscreen-Vulkan-Lauf auf der Quest die GPU-Kosten messen.
Für Stereo, Passthrough, Compositor und Bildausfälle ist ein späterer
OpenXR-Lauf erforderlich. Schon vor dem Marker-Gerätetest die
Renderleistung mit dem großen importierten Datensatz belegen.

### Nächster Viewer-Test · CT auf einer Liege

1. Die freigegebene CT-Serie mit direktem Volumenrendering darstellen.
   Für den ersten Lauf Volumenfaktor 2, 25 % Renderauflösung und 72 Hz
   als Ausgangspunkt verwenden. Die bisherige immersive Bestätigung
   gilt für MIP. Die Transferfunktion muss am Gerät separat bewertet
   werden. Beim Laden nur das importierte Volumen und den Status zeigen.
2. Liege und Volumen bei der ersten gültigen Kopfpose gemeinsam im
   OpenXR-LOCAL-Raum platzieren. Für die Ausrichtung nur die horizontale
   Blickrichtung verwenden. Danach bleibt die Liege im Raum stehen.
   In der Liegeperspektive zeigt DICOM-L nach rechts, A nach oben und
   S nach vorn vom Betrachter weg. Das ist die rechtshändige Abbildung
   `(L, -P, -S)`. Slice-Richtungen und mm-zu-m-Konvertierung bleiben
   explizit. Ortswechsel und Blickwechsel verändern die Perspektive.
3. Die Liege als einzelnen opaken Quader ergänzen. Ihre Oberkante
   über einen expliziten Abstand zum posterioren Körperbereich
   platzieren. Die luftgefüllte CT-Box eignet sich dafür nicht als
   Kontaktfläche. Liege zuerst zeichnen und Volumenstrahlen am
   ersten Liegenkontakt begrenzen. Die Tiefenprüfung der
   rasterisierten Volumenaustrittsfläche allein kann sichtbare
   Anatomie verdecken. Lage und gegenseitige Verdeckung mit einer
   asymmetrischen synthetischen Referenz prüfen.
4. Im Headset vom Fußende, von der Seite und leicht von oben auf
   dieselbe CT-Serie schauen. Prüfen, ob die Anatomie plausibel liegt,
   ob Körper und Liege sich korrekt verdecken und welche Gefäßverläufe
   bzw. Abzweigungen tatsächlich erkennbar sind. Die Messung erst
   nach bestätigtem GPU-Upload beginnen. Frametime-Spitzen und Lücken
   während dieser Sichtprüfung protokollieren. Falls Strukturdetails
   fehlen, zuerst Transferkurve und Auflösung am selben Ausschnitt
   vergleichen. Den Mesh-Pfad erst danach für dieselbe Sichtaufgabe
   bewerten.

### Hybrid-Viewer · Mac-Aufbereitung und verschiebliches CT-Fenster

1. Der Mac erzeugt aus der freigegebenen lokalen Serie ein geprüftes,
   vereinfachtes Hautmesh und ein Paket mit unveränderten HU-Blöcken,
   optional gröberen Auflösungsstufen und einer Belegungsstruktur.
   Mesh und Voxel tragen dieselbe LPS-Geometrie in Millimetern und
   einen gemeinsamen Bezug zum geprüften Quellraster. Die derzeit
   separat exportierten DICOM-Ausschnitte erhalten jeweils neue
   Referenz-UIDs. Für den Hybridpfad führt ein gemeinsames Paket die
   Transformation und Blockpositionen explizit mit.
2. Die Quest zeichnet eine dezente, teiltransparente Körperkontur und
   rendert nur das begrenzte, vom Nutzer verschiebbare Volumenfenster
   aus beiden aktuellen Augenposen. Beim Verschieben bleiben Mesh,
   Liege und CT im selben Koordinatensystem. Die Quest verwendet
   weiterhin die von OpenXR empfohlenen Auflösungen pro Auge.
   Für die Überblendung die vordere Hautfläche im aktiven Fenster
   ausnehmen oder Tiefenreihenfolge und Transparenz separat prüfen.
3. Als erster drahtloser Durchlauf ein lokales Paket über gekoppeltes
   Wireless ADB übertragen und zusammenhängende benachbarte Blöcke
   vorladen. Die Ansicht bleibt mit bereits geladenen Daten bedienbar,
   auch wenn die Verbindung unterbrochen wird. Noch fehlende Blöcke
   bleiben erkennbar ungefüllt, bis die korrekten Daten vorliegen.
   Voraussetzung für den ersten Pakettest ist ein synthetischer
   Datensatz. Die APK behält ihre bisherigen Berechtigungen.
   [Android-WLAN-Debugging](https://developer.android.com/tools/adb#wireless)
   · [Android-LAN-Berechtigungen](https://developer.android.com/privacy-and-security/local-network-permission)
   · [macOS-LAN-Datenschutz](https://developer.apple.com/documentation/technotes/tn3179-understanding-local-network-privacy)
4. Als Vergleich denselben ausgewählten Gefäßabschnitt verwenden:
   klarer Verlauf und erkennbare Abzweigungen, korrekte Lage relativ
   zur Körperoberfläche beim Verschieben, flüssige Stereoansicht und
   keine sichtbaren Blockgrenzen. GPU-Zeit pro Bildpaar und Dauer bis
   zum sichtbaren neuen Fenster bei Cache-Treffer, Cache-Fehler und
   unterbrochener Verbindung separat messen.

### Controllerfreie Bedienung

Der [Handsteuerungsentwurf](HAND_CONTROLS.md) beschreibt die Gesten für VOI,
CT-Ausrichtung, Menü und Reset sowie die Erprobung am synthetischen Phantom.

### Geplanter Umstieg auf den Mac als Steuerungsrechner

1. **Mac-Aufbereitung.** `ct_hybrid` und den AppKit-ROI-Viewer als Ausgangspunkt
   verwenden. Der Mac übernimmt Serienauswahl, DCMTK-Import, Geometrieprüfung,
   MPR zur Auswahl des Ausschnitts, Zuschneiden, Auflösungsstufen und Erzeugung
   der Körperhülle. Paketwahl, Übertragung und Prüfung des Zielgeräts können
   zunächst über CLI-Werkzeuge erfolgen. Die Quest behält das interaktive
   Stereo-Rendering, die HU-Presets, Clipping und die Controller-Bedienung.
2. **Viewer-Paket und paralleler Ladepfad.** Ein versioniertes Paket aus
   vorverarbeiteten vorzeichenbehafteten 16-Bit-HU-Voxeln in Little-Endian und
   optionalem Hautmesh zusätzlich zum bestehenden DICOM-Pfad laden. Pro
   Auflösungsstufe Rastermaße, Abstände, Mittelpunkt des ersten Voxels und
   Orientierung in DICOM-LPS-mm, den verwendeten Reduktionsfilter und die
   Position des Ausschnitts im Quellraster mitführen. Die Umrechnung nach
   XR-Metern erfolgt im Viewer.
   Paketmanifest, Nutzdatenlängen, Speicherbedarf und Prüfsummen vor Aktivierung
   prüfen. Der Paketinhalt bleibt lokal und enthält keine DICOM-Header,
   Patientenfelder oder Original-UIDs. Beide Ladepfade liefern dieselbe
   validierte Datenstruktur an den Vulkan-Upload. Der Paketpfad muss unabhängig
   von `withDicom` gebaut werden können. Der Schalter deaktiviert derzeit auch
   Teile des Hybrid-Viewers.
3. **Lokale Übergabe vom Mac.** Der Mac wählt ein Paket, überträgt es zunächst
   per USB-ADB, anschließend über gekoppeltes WLAN-ADB. In einen separaten
   Eingangsordner im privaten App-Speicher übertragen und erst nach vollständiger
   Prüfung als aktive Generation übernehmen. Eine Paketkennung bindet Hülle
   und HU-Daten an dieselbe Generation. Bei Abbruch oder beschädigtem Paket
   bleibt die zuletzt geprüfte Generation aktiv. Das Headset kann sie offline
   öffnen. Der Viewer behält seine bestehenden Berechtigungen. USB- und
   WLAN-ADB sind für den Debug-Build vorgesehen. Ein späterer Release-Transfer
   braucht einen eigenen Übergabeweg. [Android Debug Bridge](https://developer.android.com/tools/adb#wireless)
4. **Vergleich und Umschaltung.** Synthetische Referenzen prüfen exakte HU-Werte
   im identischen Raster, LPS-Orientierung, physischen Maßstab, VOI-Grenzen und
   Deckung mit der Körperhülle. Anschließend die freigegebene Forschungsserie
   lokal bei gleicher VOI-Größe, gleichem Preset und nativer Augenauflösung
   vergleichen. Ladezeit bis zum sichtbaren VOI, GPU-Zeit pro Stereobild,
   Frame-Ausfälle und Speicherbedarf gegen den bestehenden Hybridpfad messen.
   Die ausgelagerte Dekodierung verkürzt potenziell das Laden. Die GPU-Kosten
   hängen weiterhin vom gewählten VOI und dessen Raster ab.
   Offline-Kaltstart, fehlerhafte Pakete und abgebrochene Transfers auf der
   Quest prüfen. Den AppKit-Viewer um Erzeugen, Gerätewahl, Übertragen, Starten
   und Wiederherstellen des vorherigen Pakets erweitern. Erst nach
   dokumentierter Abnahme den Paketpfad zum Standard
   machen und einen Quest-Build ohne DCMTK und DICOM-Dateiauswahl erstellen.
   Die bisherige APK und ein geprüftes lokales Paket dienen als Rückfallstand.

## M4 · Machbarkeit mit Quest-Sensorik

Die vorhandene Kameraprobe bleibt dokumentiert. Die AprilTag-Installation
und die Markerprüfung am Gerät sind bis zur CT-Leistungsprüfung zurückgestellt.

Kamera-API separat anhand der installierten Horizon-OS-Version prüfen. Zugriff, Intrinsics, Extrinsics, Zeitbasis, Latenz und Verdeckungen mit passiven Phantommarkern untersuchen. Unabhängige Phantomreferenz für die Evaluation vorsehen. Einbau in den Navigationspfad hängt von reproduzierbaren Messungen und dokumentierten Unsicherheiten ab. [Meta Camera2-Funktionen auf Horizon OS](https://developers.meta.com/vr/documentation/android-apps/features-overview/)

1. Den Kamerazugriff separat und explizit starten. Am Gerät die Berechtigungsanfrage, eine per Meta-Metadaten identifizierte Passthrough-RGB-Kamera und einen kurzen Bildstrom mit Format und Zeitstempeln nachweisen. Ablehnung der Berechtigung, Unterbrechung und Wiederstart prüfen. Bilder im Arbeitsspeicher verarbeiten und nur Diagnosewerte protokollieren. [Meta Passthrough Camera API](https://developers.meta.com/vr/documentation/native/android/pca-native-overview/)
2. Intrinsics, Verzerrung, Sensorbereich und tatsächlichen Bildausschnitt erfassen. Die Zuordnung zu den Pixelkoordinaten des Streams mit einem vermessenen passiven Kalibriermuster prüfen. Kamera-Extrinsics samt Referenzrahmen protokollieren. Eine Kamera- oder Gyroskopreferenz allein bestimmt keine Transformation zum OpenXR-View-Raum. [Android CameraCharacteristics](https://developer.android.com/reference/android/hardware/camera2/CameraCharacteristics)
3. Die 2D-Erkennung mit AprilTag 3.4.5 (`tag36h11`, BSD-2-Clause) in der separaten Kameraprobe mit [gedrucktem Marker](fixtures/apriltag-tag36h11-id0-a4.pdf) und leerer Szene prüfen. Die physische Kante des schwarzen Markerquadrats nachmessen. Für spätere Poseversuche die Phantomhalterung unabhängig vermessen. Erst nach geprüfter Kalibrierung die Pose relativ zur Kamera bestimmen und Mehrdeutigkeiten bei nahezu frontaler Sicht erfassen. Statische Wiederholungen, Bewegungssequenzen und Szenen ohne Marker getrennt auswerten. Format, Auflösung, Distanz, Winkel, Beleuchtung und Unsicherheit der Referenz festhalten. Ausfallrate, falsche Detektionen, Wiedererfassungsdauer sowie Distanz- und Winkelfehler über mehrere unabhängige Starts berichten. [AprilTag-Release](https://github.com/AprilRobotics/apriltag/releases/tag/v3.4.5) · [Lizenz](https://github.com/AprilRobotics/apriltag/blob/v3.4.5/LICENSE.md)
4. Aufnahme- und Callback-Zeiten getrennt erfassen. Bei `REALTIME` die Kamera-Zeitbasis mit `elapsedRealtimeNanos` vergleichen. Für OpenXR eine separat geprüfte Abbildung auf `CLOCK_MONOTONIC` mit Unsicherheit und erneuter Prüfung nach Suspend verwenden. Bei unbekannter Zeitbasis bleiben Auswertungen auf Zeitdifferenzen derselben Kamera beschränkt. Markerdetektion und Messung bleiben in M4 vom registrierten Rendering getrennt. [Android CaptureResult](https://developer.android.com/reference/android/hardware/camera2/CaptureResult#SENSOR_TIMESTAMP) · [OpenXR-Zeitkonvertierung](https://registry.khronos.org/OpenXR/specs/1.1/man/html/xrConvertTimespecTimeToTimeKHR.html)

## M5 · Experimentelle Phantomregistrierung

Tracking und Renderer über einen typisierten Registrierungszustand mit Zeitstempel koppeln. Registrierte Anzeige bei unbekanntem oder ungültigem Zustand unterdrücken. Referenzmessungen und Fehlerfälle wie Verdeckung, Wiedererfassung, Drift und alte Posen protokollieren. Registrierung an Datensatz und Generation des XR-Referenzraums binden. Beim Wechsel des verwendeten Raums ab `changeTime` anhand der vorhergesagten Anzeigezeit ausblenden. Der Abnahmetest umfasst Neuzentrierung bei aktuellem Markerzeitstempel und prüft, dass die Anzeige erst nach gültiger Registrierung im neuen Raum und erneuter expliziter Freigabe erscheint. Nadelvisualisierung ausschließlich im Phantomexperiment, mit expliziter Freigabe unabhängig vom Markerstatus. [OpenXR-Referenzraumwechsel](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrEventDataReferenceSpaceChangePending.html)

## M6 · Dynamisches Phantom

Bewegung, Latenz und Unsicherheit gegen eine unabhängige Referenz charakterisieren. Fehlerverteilungen und Ausfälle dokumentieren. Eine klinische Weiterentwicklung wäre eine separate Entscheidung.
