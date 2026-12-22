# Simulation Wokwi du gadget

Dossier `wokwi-gadget/` : simulation du gadget sur Wokwi (ESP32 générique, radio simulée). Elle sert à démontrer la logique du gadget sans matériel : elle utilise un DHT22 et des potentiomètres à la place du MQ-4 et du RSSI, et ses broches ne sont pas celles de la carte Heltec V2. Ce n'est pas le code de la vraie carte (voir `src/gadget`).

Utilisation : créer un projet ESP32 sur wokwi.com, puis copier `sketch.ino`, `diagram.json` et `libraries.txt`.
