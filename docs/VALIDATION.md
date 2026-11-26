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
