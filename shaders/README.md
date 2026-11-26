# Stereo-Testszene

`stereo.vert` transformiert Testgeometrie und Forschungsstatus mit der jeweiligen Augenmatrix. `stereo.frag` gibt opake Farben aus. Beim Passthrough ist der Hintergrund der Projektionsschicht transparent. Der Android-Build kompiliert die GLSL-Dateien mit dem gepinnten NDK-Shadercompiler zu SPIR-V.

## Synthetisches CT

`phantom.vert` erzeugt die Volumenbox und die drei Schnittebenen.
`phantom.frag` liest die vorzeichenbehaftete 16-Bit-3D-Textur. Die
Volumendarstellung verwendet Maximumintensitätsprojektion, die MPR-Flächen
lesen aus dem mittleren Voxelindex ihrer jeweiligen Achse. Das
Darstellungsfenster beträgt −200 bis +400 HU.
