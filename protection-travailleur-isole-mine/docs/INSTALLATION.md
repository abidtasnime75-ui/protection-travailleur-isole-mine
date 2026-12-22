# Installation pas à pas (Windows)

## Prérequis

Docker Desktop, Node.js (version LTS), VS Code avec l'extension PlatformIO, Git ou GitHub Desktop.

## 1. Programmer les cartes (Heltec WiFi LoRa 32 V2)

Ouvrir le dossier du projet dans VS Code (celui qui contient directement `platformio.ini`). Pour chaque carte : la brancher seule, choisir l'environnement dans la barre bleue du bas, puis Build et Upload.

| Carte | Environnement |
|---|---|
| Gadget | `gadget` |
| Balise 1 | `balise1` |
| Balise 2 | `balise2` |
| Passerelle | `passerelle` |

Si l'Upload échoue avec « No serial data received » : maintenir le bouton PRG et appuyer sur RST pendant « Connecting... ».
Si l'erreur est « Accès refusé » : fermer le Serial Monitor et tout programme qui utilise le port (Node-RED par exemple).

Vérification : le Serial Monitor de la passerelle affiche `{"event":"boot","msg":"passerelle prete"}` puis une ligne `gateway` toutes les 30 s ; son écran OLED affiche les compteurs.

## 2. Serveur (Docker)

```
cd serveur
copy .env.example .env      (puis modifier les mots de passe et le jeton)
docker compose up -d
docker compose ps
```

| Service | Adresse |
|---|---|
| Grafana | http://localhost:3000 |
| InfluxDB | http://localhost:8086 |
| MQTT (Mosquitto) | localhost:1883 |

## 3. Node-RED (installé sur le PC)

```
npm install -g --unsafe-perm node-red
node-red
```

Sous PowerShell, si la commande est refusée : `node-red.cmd`. Dans l'éditeur (http://localhost:1880) : installer les palettes `node-red-node-serialport` et `node-red-contrib-influxdb`, importer `node-red/flux-mine.json`, régler le port COM et le jeton InfluxDB, puis Deploy.

## 4. Vérifier la chaîne

1. Le bloc « Passerelle LoRa32 » est vert (connected).
2. La fenêtre debug affiche « Trames reçues » puis « Reçu via MQTT » après un signal de vie ou un appui sur SOS.
3. Dans InfluxDB (Data Explorer, bucket `mine`), les champs `gaz`, `temp`, `rssi`... apparaissent.
4. Grafana affiche les courbes.

## Dépannage

| Problème | Solution |
|---|---|
| `failed to connect to the docker API` | Démarrer Docker Desktop et attendre qu'il soit prêt |
| Node-RED : « File not found » sur le port | Mauvais COM ou carte débranchée |
| `rx` reste à 0 | Vérifier l'alimentation du gadget et les paramètres radio identiques |
| `crc_err` augmente | Fonction `crc16` différente entre le gadget et la passerelle |
| Rien dans InfluxDB | Vérifier le jeton, l'organisation `fst` et le bucket `mine` |

## Sécurité

Configuration pour un essai local : MQTT est ouvert sans mot de passe et les identifiants par défaut doivent être changés. Ne pas exposer ces ports sur internet.
