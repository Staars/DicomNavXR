# Bedienung mit bloßen Händen

Der Forschungsviewer unterstützt auf der Quest 3 zusätzlich zur Controller-Bedienung einen Modus mit bloßen Händen. Dazu Handtracking in den Systemeinstellungen aktivieren und die Controller ablegen. Phantomregistrierung und die Freigabe registrierter Überlagerungen haben einen eigenen Trackingpfad. Die Bedienung mit getragener Quest im Sitzen und Stehen steht zur Erprobung aus.

## Bedienung

Zum Zeigen und Greifen Daumen und Zeigefinger zusammenführen. Jede Hand kann den Zielstrahl führen. Ein sichtbarer Treffpunkt markiert das gewählte Ziel vor dem Pinch. Sichtbare HUD-Schaltflächen haben vor dem dahinterliegenden VOI Vorrang. Beim Schließen der Finger wird das Ziel für diese Geste festgelegt. Ein gehaltener Klick löst seine Aktion einmal aus.

Die linke Hand öffnen, die Handfläche nach oben drehen und etwa eine Drittelsekunde halten. Über dem Handgelenk erscheint ein Menü, das der Hand folgt und zum Kopf ausgerichtet ist. Mit der rechten Hand auf einen Eintrag zielen, dann Daumen und Zeigefinger schließen. Die linke Handfläche wieder senken, um das Menü zu schließen. Das Menü funktioniert auch bei verborgenem HUD und verarbeitet rechte Pinches während es offen ist.

| Aufgabe | Geste und Rückmeldung |
| --- | --- |
| CT laden | **DICOM LADEN** im HUD oder Handgelenkmenü wählen. Der lokale Ordnerdialog verwendet die Bedienung der Quest. Beim gestarteten Hybrid-Trial lädt **HYBRID LADEN** das lokal bereitgestellte Paket erneut. |
| VOI verschieben | Auf das Volumenfenster zielen, pinchen und die Hand seitlich, nach oben oder in der Tiefe bewegen. Der hervorgehobene Rahmen folgt dem Versatz ab Griffbeginn. Beim Öffnen der Finger endet der Griff. Die bestehende VOI-Berechnung begrenzt die Mitte auf das Raster und erhält Größe und Ausrichtung des Fensters. |
| CT drehen | Mit beiden Händen auf das CT zielen und pinchen. Das geht auch aus einem gehaltenen VOI-Griff heraus. Beim zweiten Pinch werden Zoom, Platzierung und Ausrichtung als Ausgangspunkt übernommen. Die Verbindung der Hände und eine Achse der rechten Handfläche bestimmen die Drehung um die CT-Mitte. Hülle und VOI folgen gemeinsam. Das Öffnen einer Hand beendet den Zweihandgriff. |
| Szene versetzen | Beide Hände im Zweihandgriff gemeinsam bewegen. Ihr Mittelpunkt bestimmt den Versatz in drei Raumachsen. Einhändig **VERSCHIEBEN** wählen, das Handgelenkmenü gegebenenfalls schließen, das CT per Pinch fassen und die Hand bewegen. Loslassen beendet den Griff. |
| Zoom ändern | Im Zweihandgriff die Hände auseinander- oder zusammenführen. Der Zoom folgt dem Handabstand. Bei symmetrischer Bewegung bleibt die CT-Mitte stehen. **+** und **−** ändern den Zoom in Schritten von 0,1×. Für beide Varianten gilt der Bereich von 0,5× bis 2,0×. |
| HUD verbergen und öffnen | **HUD AUS** und **HUD AN** wechseln die Sichtbarkeit. Beide Befehle sind über das Handgelenkmenü erreichbar. Bei ausgeblendetem HUD kann auch die geöffnete rechte Handfläche nach oben gedreht und 350 ms gehalten werden. Dadurch erscheint rechts für vier Sekunden **HUD AN**. |
| Ausgangsansicht herstellen | **RESET** platziert das CT mit initialem VOI, Startausrichtung und Zoom 1× vor der aktuellen Kopfpose. |

**DREH X**, **DREH Y** und **DREH Z** drehen das CT pro Pinch um 15° um die jeweilige Rasterachse. **HAUT AN / HAUT AUS** schaltet die Hülle um, wenn der Datensatz eine Hülle mitbringt. **VOI ONLY** stellt die aufrechte VOI-Ansicht mit fokussiertem Ausschnitt her. Die Befehle bleiben danach verfügbar. Der HU-Eintrag wechselt durch dieselben Intensitätsfenster wie die Y-Taste am Controller. [Controllerverhalten und Geometrie im Viewer](ARCHITECTURE.md) · [Meta-Empfehlungen für indirekte Handinteraktion](https://developers.meta.com/vr/design/indirect_interactions_bp/)

### Direkte HU-Auswahl

Bei geschlossenem Handgelenkmenü und sichtbarem Zielstrahl lässt sich ein HU-Fenster direkt per Finger-Pinch auswählen. Den jeweiligen Finger und den Daumen kurz zusammenführen. Ein erneuter Pinch derselben Kombination schaltet das aktive Fenster aus und stellt den ursprünglichen Darstellungsmodus wieder her. Mehrdeutige Pinches werden übersprungen.

| Finger zum Daumen | Intensitätsfenster |
| --- | --- |
| Mittelfinger links oder rechts | 120–500 HU |
| Ringfinger links oder rechts | 180–650 HU |
| Kleiner Finger rechts | 250–1200 HU |
| Kleiner Finger links | 300+ HU, schattiert |

## OpenXR-Anbindung und Unterbrechungen

1. Der Viewer aktiviert `XR_EXT_hand_tracking` und `XR_FB_hand_tracking_aim` bei gemeinsamer Verfügbarkeit und prüft `supportsHandTracking`. Für diesen Pfad fordert er OpenXR 1.1.54 an. Meta bindet die korrigierten Aim- und Gelenkflags an Version 1.1.49 oder neuer. Wenn die XR-Laufzeit die API-Version ablehnt, startet der Viewer mit OpenXR 1.0 und Controller-Eingabe. Das Android-Manifest deklariert Handtracking als optional. [Khronos-Systemeigenschaft](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrSystemHandTrackingPropertiesEXT.html) · [Meta OpenXR SDK und Laufzeithinweise](https://developers.meta.com/vr/downloads/package/oculus-openxr-mobile-sdk/) · [Meta-Manifestangaben](https://developers.meta.com/vr/essentials/app-compatibility/)
2. Der Viewer erfasst beide Hände mit `xrLocateHandJointsEXT` im selben LOCAL-Raum zur vorhergesagten Anzeigezeit. Bei verfügbarer `XR_EXT_hand_tracking_data_source` fordert er Kameratracking bloßer Hände an. Dann haben aktive bloße Hände Vorrang vor Controller-Aktionen. Ohne diese Zusatz-Erweiterung haben aktive Controller Vorrang. `XrHandTrackingAimStateFB` liefert die Aim-Pose und die diskreten Pinchsignale der vier Finger. Handflächenpose und Handgelenkposition müssen als verfolgt und gültig vorliegen. Die Griffbewegung verwendet XR-Meter und für den Einhandzug die bestehende Rücktransformation ins VOI-Raster. [Khronos-Gelenkstatus](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrHandJointLocationsEXT.html) · [Khronos-Aim-Zustand](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrHandTrackingAimStateFB.html) · [Meta-Datenquellen](https://developers.meta.com/vr/documentation/native/android/native-capsense/)
3. Ein Griff endet bei Verlust der benötigten Pose, Fokusverlust, einem LOCAL-Wechsel oder einem geometrisch unbestimmten Zweihand-Drehrahmen. Die letzte gültige Ansicht bleibt stehen, die Griffmarkierung erlischt. Nach Wiedererfassung muss eine offene Hand mit gültigem Zielstrahl erkannt werden, bevor ein neuer Pinch wirken kann. Die beteiligte Hand pausiert App-Aktionen während einer Systemgeste. Beim Quellenwechsel enden laufende Gesten. Ein bereits gehaltener Pinch wird beim Öffnen oder Schließen des Handgelenkmenüs nicht als neuer Klick gewertet. [Khronos-Flags für Pinch und Systemgesten](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrHandTrackingAimFlagBitsFB.html)

## Vorgesehene Erprobung

| Etappe | Prüffall und erwartetes Ergebnis |
| --- | --- |
| Host mit synthetischen Posen | Pinch halten und vom HUD aufs VOI ziehen ergibt einen Klick. Einhandzug hält das VOI im Raster. Die Zweihandpose prüft den sprungfreien Übergang, Rotation, Mittelpunktversatz und beide Zoomgrenzen. Ein noch geschlossener Pinch bleibt nach Wiedererfassung wirkungslos. Weitere Fälle prüfen Öffnungsdauer, Treffer und Klicks des Handgelenkmenüs sowie eindeutige und mehrdeutige Finger-Pinches. |
| Android-Build | Den nativen arm64-Build mit dem gepinnten OpenXR-Loader bauen und das zusammengeführte Manifest auf die vorgesehenen Handtracking-Deklarationen sowie einen Offline-Betrieb ohne Netzwerkberechtigung prüfen. Dieses Ergebnis getrennt von den Host- und Gerätetests festhalten. |
| Getragene Quest 3 mit synthetischem, asymmetrischem Phantom | Jeweils links und rechts einen bekannten Ast per VOI einstellen, das Phantom beidhändig drehen, versetzen und zoomen. Denselben Ast anschließend einhändig im Sitzen ansteuern. HUD ausblenden, durch seine ehemalige Position greifen und es am Handgelenk wieder öffnen. Reset und alle vier direkten HU-Fenster mit abgelegten Controllern prüfen. Ausgangsplatzierung, Rastergrenzen und Menütreffer in beiden Augen prüfen. |
| Unterbrechungen am Phantom | Während eines Griffs eine Hand verdecken, die Hände kreuzen, das Systemmenü öffnen und zurückkehren. Bei geschlossenem Pinch darf die Szene bei Wiedererfassung nicht springen. Fehlklicks, unbeabsichtigtes Öffnen des HUD, Griffabbrüche, Zeit bis zur erneuten Bedienbarkeit und Framezeiten gegenüber dem Controllerdurchlauf festhalten. |

Die Testnotizen nennen Build, Runtime, Eingabequelle und Aufgabe. Für diese Prüfungen genügt ein lokales synthetisches Phantom.
