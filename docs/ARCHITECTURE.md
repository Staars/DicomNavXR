# Architektur
Android NativeActivity/kleine Java-Brücke nach Bedarf; C++20 Core, Vulkan über OpenXR-Grafikbindung, XR-Frame-Loop und Swapchains. Feature-Abfragen statt Annahmen. Rendering: 16-Bit-Volumen mit überprüfter HU-Abbildung, Transferfunktion, Ray Casting, MPR, später Min/Max-Bricks und Early Termination. Multiview nur bei Unterstützung. DICOM-Import über DCMTK. Geometrie anhand Image Position/Orientation Patient und Pixel Spacing prüfen; irreguläre Schichten und nicht unterstützte Formate ablehnen oder explizit resamplen. Tracking als getrenntes experimentelles Modul; Kamera-Zugriff, Intrinsics, Zeitstempel und Extrinsics zuerst verifizieren. Keine Annahme, dass Depth API medizinische Oberflächenmessung liefert. Dateiauswahl via Android Storage Access Framework, Import nur aus verifizierten lokalen Quellen; keine Netzwerkberechtigung. GPU- und CPU-Zeit getrennt messen.

Der Viewer verarbeitet synthetische CT-Serien, Phantomaufnahmen und für die Forschung freigegebene, vorab anonymisierte reale CT-Serien. Reale CT-Serien und daraus erzeugte Bilddaten bleiben bei Vorbereitung, Import, Darstellung und Export lokal auf macOS und Quest. Diese Daten sowie patientenbezogene Angaben dürfen nicht in Codex, Git, Logs oder Cloud gelangen. Experimentelles Tracking, registrierte Überlagerungen und Eingriffsversuche bleiben auf Phantome beschränkt. Der Viewer dient ausschließlich der Forschung.

Die geplanten Architektur- und Abnahmeentscheidungen zu Runtime-Erkennung, Passthrough und Referenzraumwechsel sind in der [Roadmap](ROADMAP.md) dokumentiert.

## M1 · Android und Renderpfad

Die Debug-App zielt auf Quest 3 und Android ARM64. Die Android-SDK-Werte
`minSdk 32` und `targetSdk 34` folgen Metas Empfehlung für Quest-Geräte.
Der Build verwendet Android-Plattform 37.0 mit `compileSdk 37`.
Die kleine NativeActivity-Unterklasse
zeigt native Fehler über den Android-UI-Thread an. Der Khronos-Loader kommt
als Prefab-AAR mit den Manifest-Einträgen zur Runtime-Erkennung.
[Meta-Manifestvorgaben](https://developers.meta.com/vr/documentation/native/android/mobile-native-manifest/) ·
[Meta OpenXR Support](https://developers.meta.com/vr/documentation/native/android/mobile-openxr/)

Der OpenXR-Frame-Loop verwaltet je Auge eine Vulkan-Farbswapchain und
Depth-Attachments. Die Abgabe wartet in M1 auf einen GPU-Fence. Dieses
Verhalten vereinfacht die Überprüfung der Bildübergabe und dient als
Ausgangspunkt für spätere GPU-Messungen. Ein sichtbarer Forschungshinweis
ist Teil der Szene. Passthrough liegt als Compositor-Layer unter der
Projektionsschicht und nutzt deren Quellalpha. Der erzwungene VR-Modus und
der simulierte Ausfall sind separat prüfbar. [OpenXR-Spezifikation](https://registry.khronos.org/OpenXR/specs/1.1/html/xrspec.html)

## M2 · Volumendarstellung und synthetische Referenz

Die synthetische M2-Referenz dient als Host-Fixture und kann als
DICOM-Serie für die Viewer- und Offscreen-Benchmarks erzeugt werden.
Voxelgeometrie und Ausdehnung liegen in der Quelle in Millimetern vor.
Der Renderer verwendet für das 3D-Volumen XR-Meter. Der Offscreen-Benchmark
zeichnet zusätzlich drei orthogonale Schnitte in XR-Metern.

Die GPU verwendet dieselbe 3D-Textur für beide Darstellungen. Der
Ray-Casting-Pfad sucht das Intensitätsmaximum entlang eines Strahls pro
Pixel und Auge (Maximum Intensity Projection, MIP). Die orthogonalen
MPR-Flächen lesen jeweils einen mittleren Voxelindex aus der 3D-Textur.
Die HU-Fensterung dient der Darstellung. Die gespeicherten HU bleiben
unverändert. Eine spätere Transferfunktion kann auf diesen Daten aufbauen.
[Vulkan-Bildformate](https://docs.vulkan.org/spec/latest/chapters/formats.html)

Der Upload verwendet einen wiederverwendbaren Staging-Puffer mit bis zu
16 MiB. Zwischen den Upload-Batches verarbeitet der native Thread
Android-Lifecycle-Ereignisse. Während einer Pause wartet er auf Resume,
bei Destroy bricht er den Upload ab. CPU- und GPU-Timing werden getrennt
gemessen. Messwerte aus Android Thermal und optionalen OpenXR-Erweiterungen
werden mit ihrem jeweiligen Geltungsbereich protokolliert. [Vulkan-Timestamp-Abfragen](https://docs.vulkan.org/spec/latest/chapters/queries.html) · [Android Thermal API](https://developer.android.com/ndk/reference/group/thermal)

Für MIP berechnet der Upload zusätzlich das exakte signed-HU-Maximum
jedes Blocks von bis zu 8 × 8 × 8 Voxeln. Die Zusatztextur benötigt im
500-MiB-Profil 1.024.000 Byte reine Texeldaten. Der Fragmentshader
traversiert Blöcke vom Auge weg. Sobald ein Blockmaximum den bereits
gefundenen sichtbaren Wert nicht übersteigen kann, kann der Shader den
Block überspringen. In den übrigen Blöcken prüft er die getroffenen
Voxelgrenzen. Bei gleichen Maxima bleibt das augennächste Segment
maßgeblich. Die MPR-Flächen lesen weiterhin direkt aus der HU-Textur.

## M3 · Lokaler Import und Darstellung

Der Importpfad trennt Dateiauswahl, CT-Dekodierung, Geometrievalidierung
und GPU-Upload. Der Viewer startet mit einem Statusfeld und öffnet die
Ordnerauswahl auf **A** am rechten Touch-Controller. Das kopfbezogene Feld zeigt
die aktuelle Importphase. Beim Kopieren, Dekodieren und GPU-Upload zeigt es
zusätzlich einen Fortschrittsbalken. Jede erfolgreich geladene Serie erscheint
in 1:1-Skalierung über einer virtuellen Liege. Der GPU-Upload blendet eine zuvor
geladene Serie vorübergehend aus, damit der Viewer die Ladeanzeige zügig
aktualisieren kann. Bei einem fehlgeschlagenen Ersatz erscheint die vorige Serie
wieder. Androids Storage Access
Framework liefert einen Ordner-URI. Die App prüft den lokalen System-Provider
vor dem Lesezugriff und verwendet privaten, bereinigten Zwischenspeicher.
Die Native-Seite erhält ausschließlich temporäre lokale Pfade. [Android Storage Access Framework](https://developer.android.com/guide/topics/providers/document-provider)

Die klassische CT-Serie wird als reguläres, orientiertes Voxelraster
in DICOM-LPS-Millimetern validiert. Die Reihenfolge folgt der Projektion
der Image Position auf die Schichtnormale. Die rechtshändige Abbildung
`(L, -P, -S)` in Liegenkoordinaten erhält die Rasterachsen und physischen
Abstände. Die CT-LPS-Koordinaten bleiben bis zur expliziten Umrechnung
in Meter getrennt.
Als HU werden nur unverändert repräsentierbare signed-16-Bit-Werte
übernommen. Abweichende Geometrien und unterstützte Datenformate sind
Teil der expliziten Importprüfung. [DICOM Image Plane Module](https://dicom.nema.org/medical/dicom/current/output/chtml/part03/sect_C.7.6.2.html)

Nach jedem erfolgreichen Upload legt die erste gültige, aktiv getrackte
Kopfpose die gemeinsame Pose für Volumen und Liege im OpenXR-LOCAL-Raum
fest. Das Fußende liegt zunächst 0,60 m in horizontaler Blickrichtung und
die Liegenoberkante 0,50 m unter der Augenhöhe. Der rechte Daumenstick
verschiebt die gemeinsame Pose entlang der horizontalen Kopfausrichtung.
Bei gehaltenem linkem X hebt oder senkt seine Y-Achse die Szene in LOCAL.
Die X-Achse des linken Daumensticks dreht die Szene um ihre
vertikale Achse durch den Liegenmittelpunkt. Seine Y-Achse skaliert Volumen
und Liege gleichmäßig um diesen Punkt von 0,5× bis 2×. Der Viewer speichert
den Zoomfaktor getrennt von der starren LOCAL-Pose und wendet ihn bei der
Darstellung beider Augen an. Strahlabtastung, Clipping und Liegenverdeckung
verwenden die physische Volumengeometrie. Die Steuerung verwendet eine
Totzone und die vorhergesagte Bilddauer. Die Platzierung kann den
Kopf passieren. Beim Loslassen bleiben Pose und Zoom bei Kopfbewegungen
im LOCAL-Raum verankert. Der Richtungspfeil verwendet dieselbe skalierte
Geometrie wie die Darstellung. Während des Imports, bei Fokusverlust oder
ohne aktiv getrackte Kopfpose pausiert die Bedienung.
Nach einem LOCAL-Wechsel überträgt der Viewer die Pose anhand der
Runtime-Transformation. Bei fehlender Transformation erfasst er die Pose neu.
[OpenXR-Referenzräume](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrReferenceSpaceType.html) · [LOCAL-Wechsel](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrEventDataReferenceSpaceChangePending.html) · [Touch-Controllerbindungen](https://registry.khronos.org/OpenXR/specs/1.1-khr/html/xrspec.html#_oculus_touch_controller_profile) · [Bilddauer](https://registry.khronos.org/OpenXR/specs/1.0/man/html/XrFrameState.html)

Der CT-Viewer bindet `trigger/value`, `squeeze/value`, `aim/pose` und
`grip/pose` getrennt für beide Touch-Controller. Bei abgelehnten
Bindungspfaden schlägt der Viewer die Bindungen einzeln zusätzlich
zu den bereits akzeptierten vor. Profile, abgelehnte Bindungspfade und
Wechsel der Aim- und Trigger-Aktivität werden protokolliert.
Im Simple-Controller-Profil öffnet rechts **Select** den Import und
links **Select** wählt mit dem Zielstrahl eine Schaltfläche.
Die Posen werden in LOCAL
zur vorhergesagten Anzeigezeit ermittelt. Der sichtbare Strahl folgt der
lokalen −Z-Achse der Aim-Pose. Ein Triggerklick wählt eine Schaltfläche im
kopfbezogenen Bedienfeld. Die Schaltflächen haben Vorrang bei der
Strahlauswahl. Im Hybridmodus trifft der Strahl andernfalls das sichtbare,
am Voxelraster ausgerichtete VOI. Beim Greifen mit einer Hand
speichert der Viewer die Mitte des Fensters relativ zur Grip-Pose. Beim
Ziehen überträgt er die Mitte über die aktuelle Grip-Pose und die inverse,
skalierte Volumentransformation zurück ins CT-Raster. Die Fenstergröße und
Rasterausrichtung bleiben erhalten. Nur die Fenstermitte wird bewegt und
auf das verfügbare Raster begrenzt. Rahmenfarbe und Bedienvorrang während
des Griffs folgen demselben Zustand für beide Augen. Fokusverlust,
fehlendes Grip-Tracking oder ein Wechsel des LOCAL-Bezugs beenden das Ziehen
an der letzten Position. Ein neuer Griff setzt ein Loslassen voraus.
[OpenXR-Posen](https://registry.khronos.org/OpenXR/specs/1.1-khr/html/xrspec.html#_standard_pose_identifiers) · [OpenXR-Bindungsvorschläge](https://registry.khronos.org/OpenXR/specs/1.1/man/html/xrSuggestInteractionProfileBindings.html) · [Meta Touch Plus](https://developers.meta.com/vr/documentation/native/pc/native-touch-plus-controllers/) · [Pose-Gültigkeit](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrSpaceLocationFlagBits.html)

Bei zwei gehaltenen Grifftasten hat die freie CT-Drehung Vorrang vor
dem VOI-Griff. Die Verbindungslinie zwischen beiden Griffposen und eine
Achse der rechten Griffpose bilden den Drehrahmen. Die Drehung wirkt
um die CT-Mitte und bleibt als Versatz im Liegenraum gespeichert.
Der Versatz wirkt auch auf Hybrid-Hülle, VOI und Strahltreffer. Bei
gedrehtem CT überspringt der Viewer die Liegengeometrie und den
Liegenschnitt des Volumenstrahls. Der linke Stick dreht weiterhin die
gesamte Platzierung um die vertikale Achse. Rechtes **B**, die Schaltfläche
**B RESET** und die von OpenXR gelieferte linke Menütaste verwenden
dieselbe Platzierungsfunktion wie der Import, mit der aktuellen Kopfpose.
Zoom, CT-Drehung und VOI kehren zur Startkonfiguration zurück. Bei
senkrechtem Blick bestimmt die horizontale Kopfquerachse die Orientierung.

Die [Handsteuerung](HAND_CONTROLS.md) verwendet denselben Treffertest für die
Schaltflächen im HUD und am Handgelenk. Die Menüpose folgt der verfolgten linken
Hand und richtet das Raster der Schaltflächen zum Kopf aus. Der Einhandzug misst
den Positionsversatz der Handfläche ab Griffbeginn und transformiert ihn ins
VOI-Raster. Der Zweihandgriff verwendet die Ausrichtung, den Abstand und den
Mittelpunkt beider Handflächen für Rotation, Zoom und Verschiebung. Bei einem
Wechsel der Eingabequelle endet der aktuelle Griff. Die Handsteuerung wirkt
auf die Ansicht des Forschungsviewers. Phantomregistrierung hat einen eigenen
Trackingpfad.

Linkes Y wechselt die Intensitätsfenster des Volumenstrahls und stellt
nach dem letzten Fenster den beim Start gewählten MIP- oder Transfermodus
wieder her. Die Anzeige liest dieselben unveränderten HU-Texturen.
**HAUT AN / HAUT AUS** ändert ausschließlich das Zeichnen des Hybrid-Meshes.
RESET und neuer Import aktivieren die Haut und den Startmodus wieder.
Ein Index der geschlossenen Hüllendreiecke ermittelt Oberflächenabstand
und Innenlage der Kopfmitte in Volumenkoordinaten. Beide Augen erhalten
pro Frame denselben Sichtbarkeitsfaktor. Die Hülle erreicht ihre normale
Opazität ab 16 cm Anzeigeabstand, blendet bis zur Oberfläche stetig aus
und bleibt innerhalb vollständig ausgeblendet. Bei einem Hybrid-Ausschnitt
bleibt die Körperhülle die Referenz, auch wenn sie über den CT-Ausschnitt
hinausragt. Der Volumenstrahl startet innerhalb der Volumen- oder VOI-Box
an der Near Plane und läuft zur Austrittsfläche. Der VOI bleibt ans
Voxelraster gebunden.

Der Import schätzt die Kontaktfläche und Zentrierung vor der optionalen
Volumenreduktion aus der größten 6-fach zusammenhängenden Komponente
oberhalb −200 HU auf einem Raster mit höchstens 1.048.576 Proben.
Die Komponentenmitte in L und S zentriert die Liege. Der posteriorste
Probenrand bestimmt die Bezugshöhe der Liegenoberkante. Bei weniger
als vier zusammenhängenden Proben verwendet der Viewer die CT-Boxmitte
und blendet die Liege aus. Die HU-Auswahl ist eine Darstellungsheuristik
und kann zusammenhängendes Fremdmaterial erfassen.

Die Front-to-back-Transferfunktion ist im Viewer voreingestellt. MIP
bleibt per Startparameter verfügbar. Die Clipping-Ebene
ist in Millimetern relativ zur Volumenmitte angegeben und folgt der
lokalen Schichtnormalen. Die Startoptionen und die Testschritte stehen in der
[Android-Anleitung](../android/README.md).

### Aufrechte VOI-Platzierung und schattiertes HU-Preset

**VOI ONLY** setzt die reguläre Viewer-Pose auf 1,5× Zoom und eine
aufrechte Ausrichtung mit der anterioren Seite zum Betrachter. Die
Platzierung übernimmt die horizontale Blickrichtung beim Auslösen. Die
vorderste Begrenzung der VOI-Box liegt in dieser Richtung 0,30 m vor der
Kopfposition, die Boxmitte auf Augenhöhe. Die normale Rotationsregel
blendet die Liege aus. Die Schaltfläche setzt **HAUT AUS**. VOI-Rahmen,
Ausschnittbewegung, Hautschalter und übrige Bedienung bleiben verfügbar.
Jeder Klick platziert das zu diesem Zeitpunkt gewählte Rasterfenster neu.

**SOFT 300+ HU** verwendet eine Front-to-back-Transferfunktion. Die
Extinktion steigt weich von 300 bis 480 HU an und die Farbe wechselt
zwischen 300 und 750 HU von Rot zu hellem Orange. Erreicht der Strahl
20 % kumulierte Deckkraft, berechnet der Shader die Beleuchtung aus den
lokalen, auf den Rasterabstand bezogenen Änderungen der Dichte. Schwache
Gradienten bleiben nahe der Grundhelligkeit. Das HU-Kriterium kann auch
Knochen und Verkalkung einschließen.

## M4 · Separate Kameradiagnose

Der optionale Debug-Build enthält eine 2D-Activity mit eigenem Einstieg.
Der Nutzer fordert die Laufzeitberechtigung
`horizonos.permission.HEADSET_CAMERA` an und startet die Probe separat.
Die Probe verwendet Android Camera2 aus dem vorhandenen SDK. Sie
identifiziert Passthrough-RGB über Metas `camera_source=0` und verlangt
auch die dokumentierte Links/Rechts-Kennung. Sie bevorzugt die linke
Kamera mit angekündigtem YUV-Ausgabeformat und 1280 × 960, sofern die
gewählte Kamera diese Größe meldet. [Meta Passthrough Camera API](https://developers.meta.com/vr/documentation/native/android/pca-native-overview/) · [Android Camera2](https://developer.android.com/reference/android/hardware/camera2/CameraManager)

Ein `ImageReader` empfängt bis zu acht `YUV_420_888`-Frames. Die Probe liest
Format, Abmessungen und Zeitstempel und schließt jeden Puffer im Callback.
Kamera, Capture-Session und Reader werden bei Abschluss, Fehler, Timeout
oder `onPause` geschlossen. Kameracallbacks und Lebenszyklus laufen auf
demselben Looper. [Android ImageReader](https://developer.android.com/reference/android/media/ImageReader)

Die Probe kopiert ausschließlich die Y-Ebene anhand des Zeilenabstands
in einen wiederverwendeten, dicht gepackten Arbeitsspeicherpuffer. Sie
verarbeitet vollständige Bildausschnitte mit Dimensionen ab 32 Pixeln
und höchstens 1280 × 960. Ein Hintergrundthread analysiert jeweils ein
Bild. Ist er beschäftigt, zählen weitere Bilder nur für den
Zeitstempelabgleich und als übersprungene Analysen. Bei Abbruch verwirft
die Probe ausstehende Ergebnisse. Bildpuffer bleiben im Arbeitsspeicher.
AprilTag v3.4.5 meldet `tag36h11`-IDs und je vier Ecken in der gelieferten
Bildorientierung, mit x nach rechts und y nach unten. Pro Bild werden
höchstens 16 Funde ausgegeben. Der Markerpfad enthält keine Poseberechnung.
[Android YUV_420_888](https://developer.android.com/reference/android/graphics/ImageFormat#YUV_420_888) · [AprilTag-Detektions-API](https://github.com/AprilRobotics/apriltag/blob/v3.4.5/apriltag.h)

Ab API 33 fordert die Probe die Sensorzeitbasis für die Ausgabe an und
ab API 34 explizit die Belichtungsstartzeit. Auf API 32 nutzt sie das
Standardverhalten eines YUV-Readers ohne Video-Encoder. Der Abgleich
von `Image.getTimestamp()` und `CaptureResult.SENSOR_TIMESTAMP`
erfolgt mit Nanosekundenwerten aus derselben Sitzung. Nur bei gemeldetem
`REALTIME` berechnet die Probe die Zeit bis zum Empfang auf dem
Android-Looper. Der Wert enthält die Verarbeitung bis zur Zustellung
und die Callback-Planung. XR-Uhr, Bild-zu-Display-Latenz und
XR-Kamerapose bleiben Gegenstand separater Messungen. [Android OutputConfiguration](https://developer.android.com/reference/android/hardware/camera2/params/OutputConfiguration) · [Android CaptureResult](https://developer.android.com/reference/android/hardware/camera2/CaptureResult)

Intrinsics sind Sensorkoordinaten in Pixeln und werden mit Sensorflächen
und Crop-Metadaten protokolliert. Extrinsics bleiben im vom
Android-Schlüssel `LENS_POSE_REFERENCE` bezeichneten Referenzrahmen
mit Quaternion und Metern. Optionale Felder können auf dem Quest-Build
oder mit der eingeschränkten Berechtigung fehlen. Tracking und
Registrierung haben keine Verbindung zur Probe. [Android CameraCharacteristics](https://developer.android.com/reference/android/hardware/camera2/CameraCharacteristics)
