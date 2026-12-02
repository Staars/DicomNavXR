# Verifikation und Validierung
Host: Speicherarithmetik, später Koordinaten, HU, Geometrie, Fehlerfälle. Android: Build, Lifecycle, XR-Sessionverlust, Berechtigungen, Speicherknappheit. Renderer: synthetische Referenzvolumina, MPR und Skalierung gegen unabhängige Referenz prüfen. Performance: CPU/GPU-Zeiten, ausgelassene Frames, Speicher und Temperatur über längere Sitzungen protokollieren. Phantom: unabhängige Ground Truth für sichtbaren Überlagerungsfehler und TRE; unterschiedliche Blickwinkel, Entfernungen, Verdeckung und Bewegung prüfen. Fehlerverteilungen und Ausfälle berichten, keine klinischen Grenzwerte erfinden. Hardwaretests offen, bis tatsächlich durchgeführt. Testdaten und Versionen dokumentieren.

## M1 · Abnahmeprotokoll

Für jeden Lauf Datum, Quellstand, Toolchain, Ergebnis und gegebenenfalls
bereinigte Logauszüge erfassen. Bei Quest-Tests zusätzlich Horizon OS,
OpenXR-Runtime und erkannte Extensions dokumentieren. Vor der Installation
eine gesonderte Freigabe einholen.

| Prüfung | Erwartetes Ergebnis |
| --- | --- |
| Host | CMake konfiguriert und baut den C++20-Core. CTest meldet alle vorhandenen Tests separat vom Android-Build. |
| Android-Artefakt | Gradle erzeugt eine Debug-APK mit ARM64-Bibliotheken und beiden SPIR-V-Assets. Das APK-Manifest enthält den immersiven Launcher-Einstieg, die native Bibliothekszuordnung und die Runtime-Abfragen des Loaders. Die APK fordert keine Internetberechtigung an. |
| Quest-Kaltstart | Aus dem Launcher erscheint die immersive Szene mit sichtbarem Forschungsstatus und korrekter Stereo-Parallaxe. Kopfbewegung verändert die Perspektive konsistent. |
| Lifecycle | Nach Hintergrund/Vordergrund erscheint die Szene erneut. Beenden und erneuter Kaltstart führen zur selben Darstellung. Eine fehlgeschlagene Initialisierung zeigt eine verständliche Fehleranzeige. |
| Passthrough | Bei unterstützter und verfügbarer Funktion erscheint das reale Umfeld hinter der Testszene. Der erzwungene opake Modus zeigt dieselbe Stereogeometrie vor opakem Hintergrund. |
| Passthrough-Ausfall | Nach gestartetem Passthrough wechselt ein terminaler oder simulierter Ausfall zur opaken Szene. Die Ursache erscheint im Log. Eine Simulation und ein echtes Runtime-Ereignis getrennt ausweisen. |

Die Ergebnisse für Android-Artefakt und Quest-Läufe in [STATUS.md](STATUS.md)
als eigene Einträge erfassen.

## M2 · Volumen, MPR und GPU-Baseline

Die Quest-Vorschau in dieser Tabelle bezieht sich auf den historischen
M2-Stand. Das Prüfverfahren für den aktuellen immersiven Viewer steht unter M3.

| Prüfung | Erwartetes Ergebnis |
| --- | --- |
| Host-Phantom | Reproduzierbare vorzeichenbehaftete HU-Werte, getrennte mm- und XR-Maßeinheiten, korrekte Voxelreihenfolge und unabhängige Referenz für alle drei zentralen Schnitte. |
| Android-Artefakt | ARM64-Bibliothek und vier SPIR-V-Assets. Der APK-Prüfer bestätigt außerdem das immersive Manifest und das Fehlen einer Internetberechtigung. |
| Quest-Vorschau | Beim Kaltstart erscheinen die perspektivische MIP und die beschrifteten axialen, koronalen und sagittalen MPR-Flächen. Die drei Schnitte gegen die Host-Referenz auf Achsenorientierung, asymmetrische Strukturen und Seitenverhältnisse prüfen. Für einen pixelgenauen MIP-Vergleich braucht die Referenz dieselbe Augenpose und Projektion. |
| Quest-Baseline | Bei 512 × 512 × 1000 Voxeln die tatsächlich zugewiesenen GPU-Bytes, CPU- und GPU-Zeiten, gemeldete Bildperiode, geschätzte Frame-Lücken und Thermalstatus aus dem Log erfassen. Messfenster, Laufzeit und Bedingungen notieren. 90 Hz sind das Ziel. |
| M1-Regression | M1-Testszene und deren Passthrough-Fallback auf der aktualisierten APK erneut aufrufen. |

Geräteläufe und Vergleiche mit Referenzbildern separat von Host-Tests und
Android-Cross-Build berichten. GPU- und Thermalwerte erst nach einem
tatsächlichen Quest-Lauf eintragen.

### Unabhängige Host-Referenz

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
build/phantom_tests --references build/m2-reference
```

Die sechs PGM-Dateien zeigen den jeweils mittleren Schnitt (`*-mpr.pgm`)
und eine orthographische Maximumprojektion (`*-mip.pgm`) für das
Vorschauphantom. Die unabhängige Referenz verwendet ein ganzzahliges
Koordinatengitter. Positive horizontale und vertikale Achsen laufen nach
rechts und oben. Das lineare Grauwertfenster ist −200 bis +400 HU.

| Ebene | Rechts / oben | Pixelabstand rechts × oben |
| --- | --- | --- |
| Axial | +X / +Y | 3 × 2,5 mm |
| Koronal | +X / +Z | 3 × 2 mm |
| Sagittal | +Y / +Z | 2,5 × 2 mm |

Zum Vergleich der physischen Seitenverhältnisse die Pixelabstände
berücksichtigen. Vorschau und 500-MiB-Datensatz bilden beide
384 × 320 × 500 mm ab.

## M3 · DICOM-Import, Transferfunktion und Clipping

Die Referenzserie wird ausschließlich aus synthetischen Geometrien erzeugt.
Der Generator benötigt Python 3 und keine zusätzlichen Pakete.

```bash
python3 tools/make_dicom_fixture.py build/m3-fixtures/regular
python3 tools/make_dicom_fixture.py build/m3-fixtures/irregular --irregular
python3 tools/make_dicom_fixture.py build/m3-fixtures/missing --missing-position
```

Die reguläre Serie enthält 64 klassische CT-Einzelbilder mit 96 × 80
Pixeln, 12 gespeicherten Bits in vorzeichenlosen 16-Bit-Wörtern und
`HU = 2 × StoredValue − 1024`. Die Informationsobjekte verwenden
Explicit VR Little Endian. Dateinamen und Instanznummern sind gegenüber
der räumlichen Reihenfolge invertiert. Der erwartete erste Pixelmittelpunkt
liegt bei (30, −80, 12,5) mm in DICOM-LPS. Die X-Achse des Voxelrasters
zeigt nach +P, die Y-Achse nach −L und die Z-Achse nach +S. Das Raster
misst 96 × 80 × 64 bei 4 × 3 × 5 mm Voxelabstand. In der zweiten
Serie ist eine Schicht um 1 mm versetzt. In der dritten Serie fehlt die
Image Position einer Schicht. Der Import muss beide Serien ablehnen.
[DICOM-Dateiformat](https://dicom.nema.org/medical/dicom/current/output/chtml/part10/chapter_7.html) · [DICOM-CT-Modul](https://dicom.nema.org/medical/dicom/current/output/chtml/part03/sect_C.8.2.html)

| Voxelindex (X, Y, Z) | Erwartete HU |
| --- | ---: |
| (0, 0, 0) | −1000 |
| (48, 40, 32) | 1200 |
| (24, 48, 18) | 180 |
| (70, 23, 40) | −140 |
| (45, 35, 24) | 50 |

Auf der Quest nach freigegebener Installation beim Kaltstart den leeren
Viewer und die Hinweise **NO DICOM LOADED** und **PRESS A TO LOAD DICOM**
prüfen. **A** am rechten Touch-Controller drücken, den Dialog abbrechen
und den leeren Viewer nach Rückkehr prüfen. Die unregelmäßige Serie vor
dem ersten erfolgreichen Import auswählen und die verständliche Ablehnung
prüfen. Anschließend die reguläre Serie aus einem lokalen Unterordner
offline laden. Die Ladeanzeige prüfen und den Kopf vor Abschluss in eine
andere horizontale Richtung als beim Start drehen. Nach dem Upload das
Fußende vor dem Betrachter, die Liegenoberkante unter Augenhöhe, den
Maßstab und die sichtbare Orientierung prüfen. Nach einer Kopfdrehung soll
die Szene am platzierten Ort stehen. Der Forschungsstatus zeigt `DICOM CT LOADED`
und `PRESS A TO LOAD DICOM`. Die horizontale Verschiebung mit dem rechten
Daumenstick in alle vier Richtungen prüfen. Nach einer Kopfdrehung erneut
seitlich verschieben. Mit dem linken Stick nach links und rechts drehen.
Anschließend nach oben vergrößern und nach unten verkleinern. Prüfen,
dass die Liegenmitte feststeht, CT und Liege gemeinsam drehen und skalieren
und die Liege das Volumen in beiden Augen weiterhin korrekt verdeckt.
Beide Sticks loslassen und den Kopf drehen oder seitlich bewegen. CT und
Liege behalten Pose und Zoom. Der Richtungspfeil weist bei Bedarf auf
das Volumen. Mit **A** die Ordnerauswahl öffnen und prüfen, dass Verschiebung,
Drehung und Zoom pausieren. Beim nächsten erfolgreichen Import den
Startmaßstab 1:1 prüfen.
Die unregelmäßige Serie erneut auswählen und die
Ablehnung mit weiterhin sichtbarer regulärer Serie prüfen. Die Hinweise auch mit
`--ei render_scale_percent 25` auf Lesbarkeit prüfen. Zusätzlich eine
Quelle außerhalb der erlaubten lokalen Provider testen, wenn der
Systemdialog sie anbietet. Transferfunktion und Clipping mit demselben
Volumen prüfen. Laufzeiten mit dem unveränderten M2-Benchmark vergleichen.

Für den immersiven Liegenversuch die Trial-APK aus der Quest-Bibliothek
starten und dieselbe freigegebene Serie mit Transferfunktion betrachten.
Im Startprotokoll `OpenXR render_scale_percent=100`, die empfohlenen
Pixelmaße pro Auge, `M3 dicom_volume_factor=16` und die bestätigte
Bildwiederholrate festhalten. Beim separaten Kaltstart mit
`--ei dicom_volume_factor 8` den gewählten Faktor, das resultierende
Voxelraster und 100 Prozent Augenauflösung im Protokoll prüfen. Die App
separat mit `--ei render_scale_percent 35` starten und den gewählten
Wert im Protokoll bestätigen.
Den ersten Messzeitraum bei den Trial-Vorgaben nach `M3 unregistered
DICOM volume ready` auswerten. Unter `M2 frame` stehen CPU- und GPU-Zeiten
sowie gelieferte Frames, Laufzeitlücken und verworfene Frames. Vom Fußende,
von der Seite und von leicht oben auf die Serie schauen. Verdeckung und
Detailverlust bei Faktor 16 je Perspektive festhalten. Für einen MIP-Vergleich
mit den gleichen Parametern und `--ez volume_mip true` neu starten.

Für den Vergleich mit historischen M2-Messungen die CT-Geometrie des
M2-Referenzphantoms inklusive aller HU-Werte als klassische DICOM-Serie
erzeugen.

```bash
python3 tools/make_dicom_fixture.py build/m3-fixtures/baseline-500mib --baseline-500mib
```

Die 1000 Schichten mit je 512 × 512 Pixeln enthalten zusammen 500 MiB
Pixeldaten zuzüglich DICOM-Metadaten. Der Voxelabstand X × Y × Z beträgt
0,75 × 0,625 × 0,5 mm. Der erste Pixelmittelpunkt und die Orientierung in
DICOM-LPS entsprechen der regulären M3-Serie. Die Anwendung sortiert die
Schichten anhand der räumlichen Position.

Die Host-Tests für Geometrie und HU laufen auch ohne DCMTK. Für die
zusätzliche Dekodierungsprüfung mit dem gepinnten Decoder:

```bash
cmake -S . -B build/m3-host -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DLIVERNAV_ENABLE_DICOM=ON \
  -DLIVERNAV_DCMTK_ARCHIVE=/absoluter/pfad/dcmtk-3.7.0.tar.gz
cmake --build build/m3-host
ctest --test-dir build/m3-host --output-on-failure
```

## CT-Leistung · Unbeaufsichtigter Vulkan-Lauf auf der Quest

`tools/ct_offscreen` ist ein separater NDK-Benchmark. Er verwendet
den DICOM-Importer, Volumen-Upload, Renderer und die Shader der App.
Das Standardprofil platziert zwei feste Ansichten 1,45 m vom
Volumenmittelpunkt entfernt. Es rendert CT und drei orthogonale
MPR-Schnitte. `viewer-close` nutzt die Transferfunktion und Geometrie
des immersiven Viewers samt Liege. Die Kamera sieht aus der Mitte
der rechten Seite auf das Volumenzentrum. Ihre horizontale Distanz
zur nächstgelegenen Kante von Liege oder CT beträgt 25 cm. In beiden
Profilen beträgt der Augenabstand 64 mm und der halbe Bildwinkel
0,65 rad. Je Modus laufen zwölf Aufwärmbildpaare und danach
standardmäßig 60 Messpaare. Import und Upload werden separat gemessen.
`stereo_gpu_sum` summiert die Vulkan-Zeiten beider Renderpasses.
Die immersive Messung über OpenXR erfasst den Betrieb mit Compositor,
Laufzeitsichtfeldern und Kopfbewegung.

Mit NDK 27.0.12077973 und SDK-CMake 3.22.1 konfigurieren.
`openxr_headers` zeigt auf `prefab/modules/headers/include` im
entpackten OpenXR-Loader-AAR 1.1.54. `dcmtk_src` zeigt beim
lokalen Offline-Build auf den vorbereiteten DCMTK-3.7.0-Quellbaum.

```bash
ndk="$ANDROID_HOME/ndk/27.0.12077973"
cmake_bin="$ANDROID_HOME/cmake/3.22.1/bin"
"$cmake_bin/cmake" -S tools/ct_offscreen -B build/ct-offscreen -G Ninja \
  -DCMAKE_MAKE_PROGRAM="$cmake_bin/ninja" \
  -DCMAKE_TOOLCHAIN_FILE="$ndk/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-32 \
  -DANDROID_STL=c++_static -DCMAKE_BUILD_TYPE=Release \
  -DLIVERNAV_OPENXR_HEADERS="$openxr_headers" \
  -DFETCHCONTENT_SOURCE_DIR_DCMTK="$dcmtk_src"
"$cmake_bin/cmake" --build build/ct-offscreen --target ct_offscreen
adb shell mkdir -p /data/local/tmp/livernav-ct
adb push build/ct-offscreen/ct_offscreen build/ct-offscreen/shaders \
  build/m3-fixtures/baseline-500mib /data/local/tmp/livernav-ct/
adb shell 'cd /data/local/tmp/livernav-ct && chmod 755 ct_offscreen && ./ct_offscreen baseline-500mib shaders 1680 1760 60'
```

Der separate Aufruf `./ct_offscreen --verify-viewer-table shaders` erzeugt
ein asymmetrisches synthetisches Volumen im Arbeitsspeicher. Er prüft pro
Auge, dass die Transferfunktion Gewebe über der Liege zeigt, dass helle
Voxel innerhalb der Liege unsichtbar bleiben und dass die Liege das Gewebe
bei Sicht von unten verdeckt. `viewer_table_tests` prüft die Ausrichtung,
die Kontaktposition und den Rückfall bei dünn besetzten Rasterdaten auf dem
Host. Der Test prüft auch horizontale und vertikale Verschiebung, Bewegung
durch die Betrachterposition, Drehung um die Liegenmitte, Totzonen, lange
Frameintervalle, Zoomgrenzen, die gemeinsame Skalierung um den festen
Liegenmittelpunkt und den Erhalt von Pose und Zoom beim Loslassen.

Breite und Höhe geben die Pixelmaße pro Auge in RGBA8 sRGB an. Nach der
Zahl der Messpaare kann der Faktor `1`, `2`, `4`, `8` oder `16` folgen.
Ohne Faktor oder mit `1` wird das volle Voxelraster verwendet. Für den
Nahvergleich bei 1680 × 1760 Pixeln pro Auge lautet ein Beispiel
`./ct_offscreen baseline-500mib shaders 1680 1760 60 8 viewer-close`.
Beim reduzierten Lauf protokolliert der Benchmark Rastermaße,
Voxelabstand, HU-Nutzbytes und Reduktionsdauer. Die MIP-Modi übernehmen
je Ausgabezelle das Maximum der überlappenden Quellvoxel. Die Transfermodi
verwenden überlappungsgewichtete, auf ganze HU gerundete Mittelwerte.
Beide Raster haben die physische LPS-Ausdehnung der Originalserie.

Für den lokalen Vergleich mit einer ausdrücklich freigegebenen,
deidentifizierten Serie dieselben Parameter verwenden. Nur aggregierte
Laufzeiten und technische Volumendimensionen ins Projektprotokoll
übernehmen. Dateien und Bildausgaben verbleiben lokal.

### CT-Ausschnitt im nativen Voxelraster

#### ROI auf dem Mac auswählen

`ct_roi_ui` nutzt den DICOM-Importer und Exporter von `ct_roi`. Die
App lädt die Serie im Hintergrund und zeigt den Fortschritt für Header
und Pixeldaten. Sie benötigt keine zusätzlichen Bibliotheken oder Dienste.

```bash
cmake --build build/m3-host --target ct_roi_ui
ctest --test-dir build/m3-host -R '^dicom_fixture_regular$'
open -n build/m3-host/ct_roi_ui.app --args "$PWD/build/m3-host/dicom-test-fixtures/regular"
```

Ohne Pfadangabe lässt sich die Serie über **Open DICOM Folder…** wählen.
Die Vorschau zeigt axiale, koronare und sagittale Schnitte des
ursprünglichen Rasters. Schichtregler, Indexfeld und Plus/Minus wählen
die Ebene. Die Zoomsteuerung vergrößert die Vorschau, die Scrollleisten
verschieben sie. Fensterbreite und Pegel ändern die Graustufenanzeige.

Ein Rechteck per Maus aufziehen, um die zwei sichtbaren Achsen festzulegen.
Die Tiefenachse lässt sich in einer anderen Ansicht zeichnen oder mit
**First = Slice** und **Last = Slice** an den gewählten Schichten setzen.
Die drei Zeilen unter **ROI bounds** zeigen nullbasierte, inklusive
Start- und Endindizes. Ein gestrichelter Rahmen markiert die Projektion
des Ausschnitts, wenn die angezeigte Schicht außerhalb liegt.

**Export ROI…** schreibt die ausgewählten Voxel als klassische DICOM-Serie
in einen neuen lokalen Ordner. Der Dialog beginnt in `Downloads`.
Der Export übernimmt die ursprünglichen HU und das Voxelraster.

#### ROI per Kommandozeile auswählen

`ct_roi` wird auf dem Mac mit dem Host-Build für `LIVERNAV_ENABLE_DICOM=ON`
gebaut. Der Eingabeordner enthält die Dateien genau einer vom Importer
unterstützten klassischen CT-Serie auf oberster Ebene. Dateiendungen
spielen beim Export keine Rolle. Der Zielordner muss neu sein und einen
bereits vorhandenen Elternordner haben.

```bash
cmake --build build/m3-host --target ct_roi
ctest --test-dir build/m3-host -R '^dicom_fixture_regular$'
build/m3-host/ct_roi build/m3-host/dicom-test-fixtures/regular --describe
build/m3-host/ct_roi build/m3-host/dicom-test-fixtures/regular /private/tmp/livernav-ct-roi \
  --center-mm 96 96 120
build/m3-host/ct_roi build/m3-host/dicom-test-fixtures/regular /private/tmp/livernav-ct-roi-box \
  --voxels 20 21 22 40 35 26
```

`--voxels` nimmt die nullbasierten Startindizes X, Y, Z und danach die
Anzahl der zu übernehmenden Voxel pro Achse. X zählt DICOM-Spalten, Y
DICOM-Zeilen und Z die nach LPS-Position sortierten Schichten.
`--center-mm` wählt einen Ausschnitt um die Mitte des Bildrasters. Die
Millimeterangaben beziehen sich auf die drei Rasterachsen. Jede Länge
wird auf ganze Voxel aufgerundet. Bei einem ungeraden Randunterschied hat
der Rand vor dem Ausschnitt ein Voxel weniger. Der Ausschnitt muss in
die Serie passen und mindestens zwei Schichten umfassen. Eine anatomische
Region lässt sich durch vorher festgelegte Voxelindizes auswählen.

Der Export schreibt für jede Schicht eine unkomprimierte DICOM-Datei mit
identischen ganzzahligen HU. Die Voxelmittelpunkte behalten ihre Positionen
im validierten LPS-Raster bis zur Rundung der DICOM-Dezimalfelder. Der
Exporter erzeugt Study-, Series-, Frame-of-Reference- und SOP-Instanz-UIDs
neu. Er übernimmt keine Kennungen, Freitextfelder oder privaten Attribute
der Quelle. Die abgeleitete Serie wird vor der Ausgabe durch denselben
Importer eingelesen. `ct_roi_tests` vergleicht bei zwei synthetischen
Ausschnitten die Geometrie und jeden HU mit der Quelle.
[DICOM Image Plane Module](https://dicom.nema.org/medical/dicom/current/output/chtml/part03/sect_C.7.6.2.html) · [DICOM Decimal String](https://dicom.nema.org/medical/dicom/current/output/chtml/part05/sect_6.2.html) · [DCMTK 3.7.0 dcmdata](https://support.dcmtk.org/docs/mod_dcmdata.html)

Für einen Nahvergleich die vollständige Serie und den Ausschnitt lokal
zur Quest übertragen. `ct_offscreen` erwartet bei der vollständigen
Serie `.dcm`-Dateien. Die beiden Läufe messen dieselbe Transferfunktion
bei 1680 × 1760 Pixeln pro Auge mit 60 Messpaaren. Die Nahperspektive
wird für jeden Datensatz aus dessen Volumen- und Liegengeometrie berechnet.

```bash
adb shell 'cd /data/local/tmp/livernav-ct && ./ct_offscreen full-series shaders 1680 1760 60 16 viewer-close'
adb shell 'cd /data/local/tmp/livernav-ct && ./ct_offscreen crop-series shaders 1680 1760 60 1 viewer-close'
```

Für die immersive Messung der festgelegten ROI den Debug-Start aus dem
privaten Verzeichnis verwenden. Der Start prüft das Quellraster
138 × 138 × 300 und verwendet standardmäßig Faktor 2 bei voller
Augenauflösung. Frame-Zeiten erfassen, sobald die Quest die ROI platziert hat.
[Vorbereiteten CT-Ausschnitt starten](../android/README.md#vorbereiteten-ct-ausschnitt-starten)

## Synthetischer Hybrid-Viewer

Der Generator schreibt je ein Paket mit klassischer DICOM-Serie unter
`dicom/` und passender LPS-Hülle als `envelope.obj`.

```bash
python3 tools/make_dicom_fixture.py build/ct-hybrid --hybrid
python3 tools/make_dicom_fixture.py build/ct-hybrid-2x --hybrid --hybrid-resolution 2
python3 tools/make_dicom_fixture.py build/ct-hybrid-4x --hybrid --hybrid-resolution 4
```

| Faktor pro Achse | Raster (X × Y × Z) | Voxelabstand (mm) | Pixeldaten (MiB) |
| ---: | --- | --- | ---: |
| 1 | 112 × 88 × 128 | 3 × 3 × 4 | 2,41 |
| 2 | 224 × 176 × 256 | 1,5 × 1,5 × 2 | 19,25 |
| 4 | 448 × 352 × 512 | 0,75 × 0,75 × 1 | 154 |

Alle Raster belegen dieselben 336 × 264 × 512 mm in DICOM-LPS. Der
Generator tastet die analytische Geometrie an den jeweiligen
Voxelmittelpunkten ab und rückt den ersten Voxelmittelpunkt mit
abnehmendem Abstand näher an die feste Außenkante. Die LPS-Koordinaten
der Hülle sind für alle Varianten identisch. Jede Variante erhält ihre
eigene Serien-ID, die im OBJ und in den DICOM-Dateien übereinstimmt.
[DICOM Image Plane Module](https://dicom.nema.org/medical/dicom/current/output/chtml/part03/sect_C.7.6.2.html)

Die Host-Prüfungen `hybrid_package_tests` und `hybrid_package_2x_tests`
prüfen den DICOM-Import mit Hülle, die 120 mm Fenstergröße und
einen HU-Wert im Seitenast. Für den 4×-Import kann derselbe Test direkt
mit dem Paketpfad und dem Faktor `4` aufgerufen werden. Auf der Quest
prüfen, ob die Statusanzeige das erwartete Raster meldet und wie sich die
Ladezeit und GPU-Zeit bei gleicher Perspektive und Renderauflösung ändern.

`viewer_voi_tests` prüft die Greiflogik mit synthetischen Controllerposen.
Die Fälle umfassen verfehltes Zielen, Greifen ohne Sprung, Bewegung in
drei Achsen, einen gedrehten und gezoomten CT-Raum, Rastergrenzen,
Loslassen, beide Hände und unterbrochenes Tracking oder inaktive Aktionen.

Für die Sichtprüfung auf der Quest das synthetische Hybridpaket starten.

1. Nacheinander mit beiden Controllern auf den VOI-Rahmen zielen. Beim
   Zielen auf das Fenster erscheint er gelb. Seitlich vorbei zielen und
   die Grifftaste drücken. Das Fenster darf sich dabei nicht bewegen.
2. Auf das Fenster zielen und die seitliche Grifftaste halten. Der Rahmen
   wird grün und das Fenster folgt dem Controller in drei Achsen. Dabei
   die Hülle und die Liege als festen Bezug verwenden. Loslassen und Hand
   oder Kopf weiterbewegen. Das Fenster bleibt an seiner Ablageposition.
3. Die Szene mit den Daumensticks drehen und vergrößern. Erneut greifen,
   das Fenster an einen CT-Rand ziehen und die Begrenzung kontrollieren.
4. Beim Ziehen das Systemmenü öffnen oder das Controllertracking
   unterbrechen. Nach Rückkehr mit gehaltenem Griff bleibt das Fenster
   an seiner letzten Position. Erst Loslassen, Zielen und erneutes
   Drücken bewegen es wieder. Die bisherige Bedienung mit rechtem
   Trigger und Daumensticks ebenfalls prüfen.

### Strahlen, freie Drehung und HU-Preset

`viewer_voi_tests` prüft mit synthetischen Posen auch die Schaltflächentreffer,
Triggerflanken und das Halten eines Klicks, die Drehung mit zwei Controllern
bei seitlich ausgerichteter Liege, den festen Drehpunkt sowie das Verhalten
bei Trackingverlust und beim Loslassen. Die Tests decken auch die
Oberflächendistanz, Innenlage, den Einfluss der Skalierung auf das Verblassen
und den Strahltreffer aus dem VOI heraus ab. Synthetische Fälle prüfen
eine triangulierte Abschlussfläche und die Innenlage in der Körperhülle
außerhalb eines separat zugeschnittenen CT-Rasters.

1. Im Headset das synthetische Hybridpaket starten. Mit beiden Controllern
   einzeln auf **B RESET**, **HAUT AN** und den VOI-Rahmen zielen.
   Strahlende und Hervorhebung müssen dem jeweils getroffenen Ziel folgen.
2. Beide Griffe halten. Die Controller um mehrere Achsen drehen.
   Hülle und VOI sollen gemeinsam um die CT-Mitte drehen und die Liege
   soll verschwinden. Einen Griff zuerst loslassen. Die CT-Ausrichtung
   bleibt erhalten und der gehaltene Griff übernimmt das VOI nicht.
3. Beide Griffe loslassen, die Szene per Stick verschieben, drehen und
   zoomen. Mit linkem **X** und rechtem Stick auch beide Höhenrichtungen
   prüfen. Einige Schritte gehen, die Blickrichtung ändern und **B RESET**
   klicken. Die Startplatzierung muss vor der aktuellen Kopfpose
   erscheinen. Sichtbare Liege, Zoom 1×, initiales VOI, Startdarstellung
   und eingeschaltete Haut prüfen.
   Nach dem Klick den Trigger halten und den Strahl vom Knopf wegbewegen.
   Dabei darf der Trigger das VOI nicht bewegen.
   Die Platzierung erneut verschieben und ohne Zielstrahl rechts **B** drücken.
   Den gleichen Ausgangszustand prüfen. Die linke Menütaste ebenso prüfen,
   wenn die Laufzeit sie an die App liefert.
4. Bei sichtbarem CT abwechselnd **HAUT AN/AUS** und linkes **Y** betätigen.
   Die Hautschaltfläche betrifft nur die Hülle. Fünf Y-Klicks müssen
   120–500, 180–650, 250–1200 HU, **SOFT 300+ HU** und die Startdarstellung
   wählen.
   Langes Halten zählt als ein Klick. In den HU-Fenstern bleibt das
   synthetische Weichgewebe mit 44 HU transparent. Die in der
   Startposition sichtbaren hellen Gefäßäste erscheinen im dritten
   Fenster. Für die ersten beiden Fenster das VOI beispielsweise auf
   die synthetischen Strukturen mit 186 oder 280 HU bewegen.
   Die HU-Fenster auch mit einem synthetischen reinen CT-Volumen prüfen.
5. Bei aktivierter Haut langsam hineingehen oder das CT per Stick über
   die Kopfposition bewegen. Die Haut muss für beide Augen gemeinsam
   verblassen und innerhalb unsichtbar sein. Beim Herausbewegen muss
   sie wieder erscheinen. Das CT im Hybrid-VOI muss aus dem Inneren
   sichtbar bleiben, sofern der Blick das VOI trifft. Den Übergang
   bei Zoom 2× und nach einer freien Drehung erneut prüfen.

## Hybrid-Viewer mit lokaler Forschungsserie

Für manuelle Vergleichs- und GPU-Tests dient die bereits freigegebene,
anonymisierte lokale CT-Serie als Eingabe. Die automatisierten Regressionstests
verwenden weiterhin synthetische Testdaten.

```bash
cmake --build build/m3-host --target ct_hybrid
build/m3-host/ct_hybrid "$local_series_dir" "$new_local_package_dir" 4
```

`ct_hybrid` liest einen einzelnen Serienordner über den DICOM-Importer.
Die grobe Hülle folgt der Außengrenze der größten zusammenhängenden
Region über −200 HU auf dem abgetasteten Raster. Sie liegt in den
DICOM-LPS-Koordinaten des Volumens. Das Werkzeug reduziert das Volumen
auf dem Mac per Maximum pro Zelle, im Beispiel mit Faktor 4. Für
den Vergleich mit feinerem Raster den Export mit Faktor 2 in einem
neuen Zielordner wiederholen. Lokale Hybridpakete dürfen bis zu 1024
DICOM-Dateien mit insgesamt bis zu 160 MiB enthalten. Der Export legt neue
Studien-, Serien-, Referenzrahmen- und Instanz-IDs an und prüft beim
erneuten Import die HU-Werte des exportierten Rasters sowie die
Serienzuordnung der Hülle.

Das Paket lokal halten und in den privaten Quest-App-Ordner
`no_backup/ct-hybrid` übertragen. Der CT-Trial startet das Paket
mit `load_staged_hybrid=true` bei 100 % Renderauflösung. Sobald das
Headset `HYBRID` anzeigt, Fensterbewegung, Hülle und Bildfluss prüfen.
Für die Messung GPU-Zeiten und vorhergesagte Frame-Lücken nach der
Platzierung erfassen.

Für den Hybridtest im ursprünglichen Raster einen begrenzten mittigen
Ausschnitt ohne Volumenreduktion exportieren.

```bash
build/m3-host/ct_hybrid "$local_series_dir" "$new_native_roi_dir" 1 --center-mm 160 160 200
```

Diese Box dient dem Leistungsvergleich. Sie wird um die Mitte des
Quellrasters gelegt. Der Export übernimmt die nativen Voxel mit ihrem
Abstand, ihrer Ausrichtung und ihren HU-Werten. Die Hülle entspricht dem
vollständigen Quellraster. Die Paketdatei beschreibt den Ausschnitt über
den ersten Voxelindex im Quellraster. Der Viewer prüft Hülle und
Ausschnitt gegen dieses Raster und platziert die virtuelle Liege anhand
der vollen Hülle. Im Modus `HYBRID ROI` lässt sich das CT-Fenster nur
innerhalb des verfügbaren nativen Ausschnitts bewegen.

## M4 · Geräteabnahme der Camera2-Probe

Zielgerät ist die Meta Quest 3 mit inkrementellem Build
`53145330026600520`. Erfasst werden das tatsächlich verwendete Gerät,
der inkrementelle Build, die Horizon-OS-Anzeigeversion, APK-Version,
System-Passthrough und das Berechtigungsergebnis. Der Ablauf beginnt
mit dem expliziten Start der [Diagnose-Activity](../android/README.md#m4--kameraprobe-auf-der-quest-3).
Leere Testumgebung oder Phantom für die gesamte Probe verwenden.

| Fall | Erwarteter Befund |
| --- | --- |
| Diagnose öffnen und Start auslassen | Kein Laufzeitzugriff und keine `start`-Zeile. |
| Berechtigung verweigern | `permission_denied` und weiterhin kein Burst. |
| Zustimmung und expliziter Start | Mindestens eine Kamera meldet Meta-Quelle `0` und Position `0` oder `1`. Die Probe wählt einen angekündigten `YUV_420_888`-Stream. |
| Burst vollständig | Acht Bilder der gewählten Größe und acht Capture-Ergebnisse mit acht exakt übereinstimmenden Sensorzeitstempeln. Abschluss mit `end reason=complete`. |
| Kamera nicht verfügbar, belegt oder Zeitlimit | Aussagekräftiger Abschlussgrund mit Anzahl empfangener Bilder, Ergebnisse und Treffer. Probe kann danach erneut manuell gestartet werden. |
| Diagnose im laufenden Burst verlassen | `end reason=paused`. Ein neuer Burst braucht einen neuen Tastendruck. |
| Standard-Debug-APK | APK-Prüfer bestätigt die Abwesenheit von Kameraberechtigung, Probe-Activity und Marker-Detektor. Der bisherige immersive Start und ein lokaler synthetischer DICOM-Import funktionieren auf der Quest. |

Für die positive Probe die gemeldeten Intrinsics, Distortion,
Sensorflächen, YUV-Ausgabegröße, Quaternion, Translation,
Pose-Referenz und Zeitbasis aufnehmen. `null` und unbekannte
Zeitbasis als eigenen Befund erfassen. Bei `REALTIME` sind die Werte
von `receive_after_exposure_ns` Android-Empfangszeiten. Eine
photonische Latenzmessung verlangt eine unabhängige Referenz.

### Passiver AprilTag in Bildpixeln

Die [Druckanleitung](../android/README.md#passiven-marker-vorbereiten)
führt zur Vorlage für `tag36h11`, ID 0. Die 8 × 8 Module des äußeren
schwarzen Quadrats ergeben bei 100 % eine Kantenlänge von 80 mm.
Die Vorlage wurde mit `apriltag_to_image` aus AprilTag v3.4.5 erzeugt.
[AprilTag-Lizenz](../android/app/src/cameraProbe/assets/licenses/AprilTag-BSD-2-Clause.txt)

| Fall | Erwarteter Befund |
| --- | --- |
| Flacher, vollständig sichtbarer Marker | `marker_frames` > 0 und mindestens einmal `family=tag36h11 id=0` mit vier endlichen Pixelpaaren innerhalb des Bildes. Die Ecken folgen der kontrastierenden Grenze des äußeren schwarzen Quadrats. |
| Leere Testumgebung | `marker_frames` > 0 und `marker_detected_frames=0`. |
| Marker erneut vollständig sichtbar | Ein manuell neu gestarteter Burst erkennt wieder ID 0. |
| Pause während des Bursts | `end reason=paused`. Keine später nachgereichten Markerzeilen aus diesem Burst. |

Für Positiv- und Negativlauf jeweils `images`, `matched_timestamps`,
`marker_frames`, `marker_detected_frames`, `marker_skipped_busy`,
`marker_unsupported` und `marker_errors` festhalten. `marker_frame` und
`marker` enthalten denselben Bildindex und Sensorzeitstempel wie der
zugehörige `image`-Eintrag. Bei diesem Geräte-Build gilt die zuvor
gemessene Zeitbasis `UNKNOWN_sensor_only`. Die Eckwerte bleiben in den
gelieferten Bildpixeln und haben keinen Bezug zur XR-Uhr, der Kamerapose
oder zum Referenzraum der Darstellung.

## Quest-Sichtprüfung für VOI ONLY und SOFT 300+ HU

1. Hybridpaket im normalen Modus laden, das VOI aus der Mitte verschieben und
   ein HU-Preset auswählen. Mit dem Controller auf **VOI ONLY** rechts neben
   **B RESET** zielen und auslösen.
2. Prüfen, dass der gewählte Ausschnitt aufrecht, frontal und bei 1,5×
   auf Augenhöhe steht. Die vorderste Begrenzung der VOI-Box liegt in
   horizontaler Blickrichtung 30 cm vor der Kopfposition. Körperhülle und
   Liege sind ausgeblendet. Der VOI-Rahmen bleibt sichtbar, der Ausschnitt
   bleibt beim Seitwärtsschritt im Raum stehen.
3. Das Fenster per Griff und anschließend mit rechtem Trigger plus
   Daumensticks verschieben. Danach Hautschalter, Zoom und Drehung prüfen.
   **VOI ONLY** erneut auslösen und prüfen, dass der verschobene Ausschnitt
   wieder bei 1,5× vor der aktuellen Kopfposition steht. Rechts **B**
   drücken und die Startplatzierung prüfen.
4. Mit linkem **Y** durch alle HU-Presets schalten. Der synthetische
   Offscreen-Test `ct_offscreen --verify-shaded-vessels <shader-dir>` prüft
   in beiden Augen den weichen Deckkraftverlauf oberhalb 300 HU, die
   Farbänderung und die Überlagerung hintereinanderliegender Strukturen.
   In der freigegebenen Forschungsserie Gefäßverläufe, Rauschen und den
   Eindruck der Schattierung lokal beurteilen.
5. Bei gleicher VOI-Größe und nativer Augenauflösung GPU-Bildzeiten und
   Bildausfälle für **SOFT 300+ HU** und **250–1200 HU** getrennt erfassen.
   Das Headset sowohl von außen als auch bei Eintritt in das VOI bewegen.
## Glatte Hülle, HUD und Quest-Leerlauf

- Mit dem synthetischen Hüllen-Test eine zur Stirnseite offene Lungenkavität
  und einen separaten Tisch prüfen. Die Hülle soll geschlossen sein und
  die Kavität überbrücken. Beim Aktualisieren muss DICOM bytegleich bleiben.
- Auf der Quest den rechten Stick drücken. Das HUD und seine Trefferflächen
  verschwinden. Durch die ehemalige HUD-Position hindurch das VOI greifen.
  Den rechten Stick erneut drücken und RESET im eingeblendeten HUD wählen.
- Die Quest im Betrieb für die eingestellte Auto-Sleep-Dauer abnehmen. Bei
  gemeldeter Abwesenheit soll der Viewer keine Projektion mehr einreichen.
  Nach dem Aufsetzen sollen Szene und Platzierung wieder sichtbar sein.
