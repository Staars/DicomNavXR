# Stereo-Testszene

`stereo.vert` transformiert Testgeometrie und Forschungsstatus mit der jeweiligen Augenmatrix. `stereo.frag` gibt opake Farben aus. Beim Passthrough ist der Hintergrund der Projektionsschicht transparent. Der Android-Build kompiliert die GLSL-Dateien mit dem gepinnten NDK-Shadercompiler zu SPIR-V.

## Synthetisches CT

`phantom.vert` erzeugt die Volumenbox und die drei Schnittebenen.
`phantom.frag` liest die vorzeichenbehaftete 16-Bit-3D-Textur. Die
Volumendarstellung verwendet Maximumintensitätsprojektion, die MPR-Flächen
lesen aus dem mittleren Voxelindex ihrer jeweiligen Achse. Das
Darstellungsfenster beträgt −200 bis +400 HU.

## Transferfunktion und Clipping

Die Shader verwenden für Synthetik und importierte CT-Serien denselben
HU-Texturpfad. Bei aktivierter Transferfunktion integriert der
Fragmentshader pro getroffener Voxelstrecke die Opazität nach
`1 - exp(-Extinktion * Länge_in_mm)` und akkumuliert vormultiplizierte
Farbe vom Auge weg. Die weiche Komponente steigt linear von −200 bis
+80 HU, die dichte von +120 bis +600 HU. Ihre Extinktionsgewichte sind
0,008 und 0,042 pro Millimeter. Blöcke mit Maximalwerten bis −200 HU
tragen keine Farbe bei. Ab einer Opazität von 254/255 endet die
Integration.

Die optionale Clipping-Ebene begrenzt den Strahlabschnitt vor der
Voxeltraversierung. Sie erhält Punkte mit lokaler Z-Koordinate ab dem
gewählten Abstand von der Volumenmitte. MPR verwendet weiterhin das
Grauwertfenster und dieselbe Clipping-Ebene.

## Transferfunktion und Clipping

Die Android-Startoptionen wählen GLSL-Spezialisierungen für MIP,
Front-to-back-Transferfunktion und Clipping. Die Transferfunktion
verwendet lineare HU-Rampen und die physische Segmentlänge in mm, um
prämultiplizierte Farbe und Alpha zu integrieren. Bei einer verbleibenden
Transmittanz von höchstens 1/255 endet der Strahl früh. Die Clipping-Ebene
begrenzt Strahlsegmente und die MPR-Anzeige in der lokalen Z-Achse.
