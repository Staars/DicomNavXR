# Stereo-Testszene

`stereo.vert` transformiert Testgeometrie und Forschungsstatus mit der jeweiligen Augenmatrix. `stereo.frag` gibt opake Farben aus. Beim Passthrough ist der Hintergrund der Projektionsschicht transparent. Der Android-Build kompiliert die GLSL-Dateien mit dem gepinnten NDK-Shadercompiler zu SPIR-V.

## DICOM-Volumen

`phantom.vert` erzeugt die Volumenbox und die drei Schnittebenen des
Offscreen-Benchmarks.
`phantom.frag` liest die vorzeichenbehaftete 16-Bit-3D-Textur. Die
Volumendarstellung verwendet Maximumintensitätsprojektion, die MPR-Flächen
lesen aus dem mittleren Voxelindex ihrer jeweiligen Achse. Das
Darstellungsfenster beträgt −200 bis +400 HU.

## Transferfunktion und Clipping

Die Shader lesen das importierte CT als HU-Textur. Bei aktivierter Transferfunktion integriert der
Fragmentshader pro getroffener Voxelstrecke die Opazität nach
`1 - exp(-Extinktion * Länge_in_mm)` und akkumuliert vormultiplizierte
Farbe vom Auge weg. Die weiche Komponente steigt linear von −200 bis
+80 HU, die dichte von +120 bis +600 HU. Ihre Extinktionsgewichte sind
0,008 und 0,042 pro Millimeter. Blöcke mit Maximalwerten bis −200 HU
tragen keine Farbe bei. Ab einer Opazität von 254/255 endet die
Integration.

Die Gefäßfenster 120–500, 180–650 und 250–1200 HU nutzen dieselbe
Traversierung. Die Opazität ist an und außerhalb beider Grenzen null.
Die Extinktion steigt über 40 HU auf 0,055 pro Millimeter und fällt
in den letzten 75 HU wieder auf null. Die unteren beiden Fenster
betonen moderate bis starke Kontrastanreicherung und dämpfen sehr
dichte Strukturen. Das dritte Fenster lässt absichtlich auch sehr hohe
HU zu, etwa die hellen Gefäßäste der synthetischen Testserie.
Die Anzeige arbeitet mit Intensitäten. Knochen und andere Strukturen
im selben HU-Bereich können sichtbar sein. Die Fenster sind
Darstellungsvorgaben und keine Segmentierungsgrenzen.
[Vergleichswerte zur abdominalen CTA](https://www.nature.com/articles/s41598-018-35918-y)

Die optionale Clipping-Ebene begrenzt den Strahlabschnitt vor der
Voxeltraversierung. Sie erhält Punkte mit lokaler Z-Koordinate ab dem
gewählten Abstand von der Volumenmitte. Die MPR des Offscreen-Benchmarks
verwendet das Grauwertfenster und dieselbe Clipping-Ebene.

## Verdeckung durch die Liege

Der immersive Viewer zeichnet zuerst den opaken Liegenquader. Der
Fragmentshader schneidet den Strahl jedes Auges mit demselben Quader im
Liegenraum und traversiert die sichtbaren Voxel bis zum ersten Kontakt.
Die Tiefe des resultierenden Voxels geht in den Vulkan-Tiefentest ein.
Die Transferfarbe wird vormultipliziert über die Liege oder den Hintergrund
geblendet. [Vulkan-Tiefenersetzung](https://docs.vulkan.org/spec/latest/chapters/fragops.html#fragops-shader-depthreplacement)

Bei freier CT-Drehung deaktiviert derselbe Darstellungszustand sowohl
den Liegenquader als auch den Liegenschnitt im Fragmentshader.
