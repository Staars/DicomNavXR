# Architektur
Android NativeActivity/kleine Java-Brücke nach Bedarf; C++20 Core, Vulkan über OpenXR-Grafikbindung, XR-Frame-Loop und Swapchains. Feature-Abfragen statt Annahmen. Rendering: 16-Bit-Volumen mit überprüfter HU-Abbildung, Transferfunktion, Ray Casting, MPR, später Min/Max-Bricks und Early Termination. Multiview nur bei Unterstützung. DICOM-Import über DCMTK als Android-Build; ausschließlich synthetisch erzeugte DICOM-Serien und DICOM-Phantomaufnahmen. Geometrie anhand Image Position/Orientation Patient und Pixel Spacing prüfen; irreguläre Schichten und nicht unterstützte Formate ablehnen oder explizit resamplen. Tracking als getrenntes experimentelles Modul; Kamera-Zugriff, Intrinsics, Zeitstempel und Extrinsics zuerst verifizieren. Keine Annahme, dass Depth API medizinische Oberflächenmessung liefert. Dateiauswahl via Android Storage Access Framework, Import nur aus verifizierten lokalen Quellen; keine Netzwerkberechtigung. GPU- und CPU-Zeit getrennt messen.

Die geplanten Architektur- und Abnahmeentscheidungen zu Runtime-Erkennung, Passthrough und Referenzraumwechsel sind in der [Roadmap](ROADMAP.md) dokumentiert.

## M1 · Android und Renderpfad

Die Debug-App zielt auf Quest 3 und Android ARM64. Die Android-SDK-Werte
`minSdk 32`, `targetSdk 34` und `compileSdk 34` folgen Metas
Empfehlung für aktuelle Quest-Geräte. Die kleine NativeActivity-Unterklasse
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

## M2 · Synthetische Volumendarstellung

Das synthetische Phantom legt HU als vorzeichenbehaftete 16-Bit-Werte ab.
Seine Voxelgeometrie ist in Millimetern definiert. Der Renderer verwendet
die physikalische Ausdehnung in XR-Metern für das 3D-Volumen und die
orthogonalen Schnitte. Die Darstellung bleibt eine lokale Testszene für
Phantomdaten.

Die GPU verwendet dieselbe 3D-Textur für beide Darstellungen. Der
Ray-Casting-Pfad sucht das Intensitätsmaximum entlang eines Strahls pro
Pixel und Auge (Maximum Intensity Projection, MIP). Die orthogonalen
MPR-Flächen lesen jeweils einen mittleren Voxelindex aus der 3D-Textur.
Die HU-Fensterung dient der Darstellung. Die gespeicherten HU bleiben
unverändert. Eine spätere Transferfunktion kann auf diesen Daten aufbauen.
[Vulkan-Bildformate](https://docs.vulkan.org/spec/latest/chapters/formats.html)

Der Upload verwendet einen wiederverwendbaren Staging-Puffer mit bis zu
16 MiB für die beiden eingebauten Volumina. Zwischen den Upload-Batches
verarbeitet der native Thread Android-Lifecycle-Ereignisse. Während einer
Pause wartet er auf Resume, bei Destroy bricht er den Start ab. Die
Debug-Konfiguration optimiert die Volumengenerierung in ihrer eigenen
Übersetzungseinheit. CPU- und GPU-Timing werden getrennt gemessen. Messwerte
aus Android Thermal und optionalen OpenXR-Erweiterungen werden mit ihrem
jeweiligen Geltungsbereich protokolliert. [Vulkan-Timestamp-Abfragen](https://docs.vulkan.org/spec/latest/chapters/queries.html) · [Android Thermal API](https://developer.android.com/ndk/reference/group/thermal)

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
und GPU-Upload. Androids Storage Access Framework liefert einen
Ordner-URI. Die App prüft den lokalen System-Provider vor dem Lesezugriff
und verwendet privaten, bereinigten Zwischenspeicher. Die Native-Seite
erhält ausschließlich temporäre lokale Pfade. [Android Storage Access Framework](https://developer.android.com/guide/topics/providers/document-provider)

Die klassische CT-Serie wird als reguläres, orientiertes Voxelraster
in DICOM-LPS-Millimetern validiert. Die Reihenfolge folgt der Projektion
der Image Position auf die Schichtnormale. Die Abbildung auf XR-Meter
erhält die Richtungen und physischen Abstände. Der Darstellungsursprung
liegt in der Testszene. CT-LPS und XR sind unterschiedliche Räume.
Als HU werden nur unverändert repräsentierbare signed-16-Bit-Werte
übernommen. Abweichende Geometrien und unterstützte Datenformate sind
Teil der expliziten Importprüfung. [DICOM Image Plane Module](https://dicom.nema.org/medical/dicom/current/output/chtml/part03/sect_C.7.6.2.html)

Das Volumen kann weiterhin als MIP oder mit einer
Front-to-back-Transferfunktion dargestellt werden. Die Clipping-Ebene
ist in Millimetern relativ zur Volumenmitte angegeben und folgt der
lokalen Schichtnormalen. Sie wirkt auf den Volumenpfad und die
Raster-MPR. Die Startoptionen und die Testschritte stehen in der
[Android-Anleitung](../android/README.md).
