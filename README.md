# LiverNavXR
Autarker Forschungsprototyp für CT-Volumenvisualisierung auf Meta Quest 3. Langfristiges Forschungsziel: MR bei Leberpunktionen, ausschließlich Phantomversuche bis zur erforderlichen klinischen und regulatorischen Freigabe.

## Start auf macOS (M4, 24 GB)
1. ZIP entpacken, Terminal im Projekt öffnen.
2. `bash setup_macos.sh` prüft Werkzeuge; `bash setup_macos.sh --install` installiert nach ausdrücklicher Wahl Homebrew-Pakete (Homebrew muss vorhanden sein).
3. Android Studio öffnen, SDK/NDK/CMake über SDK Manager installieren; Versionen mit Codex anhand offizieller Dokumentation abstimmen.
4. `cmake -S . -B build -G Ninja && cmake --build build && ctest --test-dir build --output-on-failure`
5. Ordner in Codex öffnen und MASTER_PROMPT.md als Auftrag verwenden.
6. Quest-Entwicklermodus und USB-Debugging einrichten; `adb devices` prüfen.

Der Host-Build prüft den C++20-Core. Das [Android-Projekt](android/README.md) enthält die Build- und ADB-Befehle für die native OpenXR/Vulkan-App mit synthetischer Volumendarstellung und MPR. Der [Projektstand](docs/STATUS.md) weist den APK-Build und die Quest-Abnahme getrennt aus. Verwendung ausschließlich für Forschung mit synthetischen Daten und Phantomen.

Referenzen: https://registry.khronos.org/OpenXR/ ; https://registry.khronos.org/vulkan/ ; https://developer.android.com/ndk ; https://developers.meta.com/horizon/ (API- und Versionsstand vor Implementierung prüfen).

## Projektfortschritt

Der [Implementierungsplan](docs/ROADMAP.md) enthält die Abnahmekriterien. Der [Projektstand](docs/STATUS.md) enthält die geprüfte Toolchain, Testergebnisse und offene Punkte für die nächste Session.
