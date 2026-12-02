# LiverNavXR
Autarker Forschungsprototyp für CT-Volumenvisualisierung auf Meta Quest 3 mit lokaler CT-Vorbereitung auf macOS. Experimente zu Tracking, registrierten Überlagerungen und MR-gestützten Leberpunktionen finden ausschließlich an Phantomen statt. Klinische Nutzung und Patientenentscheidungen sind ausgeschlossen.

## Start auf macOS (M4, 24 GB)
1. ZIP entpacken, Terminal im Projekt öffnen.
2. `bash setup_macos.sh` prüft Werkzeuge; `bash setup_macos.sh --install` installiert nach ausdrücklicher Wahl Homebrew-Pakete (Homebrew muss vorhanden sein).
3. Android Studio öffnen, SDK/NDK/CMake über SDK Manager installieren; Versionen mit Codex anhand offizieller Dokumentation abstimmen.
4. `cmake -S . -B build -G Ninja && cmake --build build && ctest --test-dir build --output-on-failure`
5. Ordner in Codex öffnen und MASTER_PROMPT.md als Auftrag verwenden.
6. Quest-Entwicklermodus und USB-Debugging einrichten; `adb devices` prüfen.

Der Host-Build prüft den C++20-Core. Die native OpenXR/Vulkan-App zeigt lokal ausgewählte DICOM-Serien als 3D-Volumen. Die [Handsteuerung](docs/HAND_CONTROLS.md) ergänzt die Controller-Bedienung. Build- und ADB-Befehle stehen in der [Android-Anleitung](android/README.md). Der [Projektstand](docs/STATUS.md) weist den APK-Build und die Quest-Abnahme getrennt aus.

Der Forschungsviewer verarbeitet synthetische CT-Serien, Phantomaufnahmen und für die Forschung freigegebene, vorab anonymisierte reale CT-Serien. Reale CT-Serien und daraus erzeugte Bilddaten bleiben lokal auf Mac und Quest. Diese Daten sowie patientenbezogene Angaben gehören weder in Codex noch in Git, Logs oder Cloud. Die Quest-App benötigt keine Netzwerkberechtigung.

Referenzen: https://registry.khronos.org/OpenXR/ ; https://registry.khronos.org/vulkan/ ; https://developer.android.com/ndk ; https://developers.meta.com/horizon/ (API- und Versionsstand vor Implementierung prüfen).

## Projektfortschritt

Der [Implementierungsplan](docs/ROADMAP.md) enthält die Abnahmekriterien. Der [Projektstand](docs/STATUS.md) enthält die geprüfte Toolchain, Testergebnisse und offene Punkte für die nächste Session.
