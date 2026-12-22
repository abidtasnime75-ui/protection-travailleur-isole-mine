# Protection du travailleur isolé en mine

Gadget connecté LoRa et supervision en surface. Projet de 3ème année de licence en systèmes embarqués et IoT, Faculté des Sciences de Tunis (FST), Université de Tunis El Manar, année 2026/2027.

Réalisé par Tasnim Abid et Wala Ouaili. Encadré par Chaker Essid. Matière : Réseaux sans fils.

## Le principe

Dans une mine, un travailleur isolé n'a ni réseau mobile ni GPS. Un gadget porté par le travailleur envoie par radio LoRa un signal de vie et des alertes (SOS) à une passerelle placée à l'entrée. Deux balises fixes lui permettent de déduire une zone approximative grâce au RSSI. Un PC de surveillance en surface décode, stocke et affiche les données.

```
 Balise 1   Balise 2
    \         /     identifiant toutes les 5 s (LoRa)
     v       v
  +-----------------+    trame de 12 octets    +---------------+
  | GADGET          |------------------------->| PASSERELLE    |
  | capteurs + SOS  |        (LoRa 868 MHz)    | LoRa -> USB   |
  +-----------------+                          +-------+-------+
                                                       | JSON série
                                        +--------------v--------------+
                                        | PC : Node-RED -> MQTT       |
                                        |      -> InfluxDB -> Grafana |
                                        +-----------------------------+
```

## Contenu du dépôt

| Dossier | Contenu |
|---|---|
| `src/gadget` | Code du gadget : MPU, DHT11, MQ-4, bouton SOS, écoute des balises, émission |
| `src/balise` | Code des balises (identifiant fixé par `BALISE_ID`) |
| `src/passerelle` | Code de la passerelle : réception LoRa, contrôle CRC16, JSON sur l'USB |
| `platformio.ini` | Un environnement par carte : `gadget`, `balise1`, `balise2`, `passerelle` |
| `serveur/` | `docker-compose.yml` (Mosquitto, InfluxDB, Grafana) et configuration |
| `node-red/` | Flux Node-RED à importer |
| `docs/` | Installation, protocole, rapport PDF, schémas, images |
| `simulation/` | Simulation Wokwi du gadget |

## Matériel

4 cartes Heltec WiFi LoRa 32 V2 (1 gadget, 2 balises, 1 passerelle), MPU6050, DHT11, MQ-4, un bouton, deux résistances de 10 kΩ pour le diviseur de tension du MQ-4, power banks 5 V.

Câblage du gadget : voir `docs/schemas/cablage-gadget.png` et la section 6 du rapport.

## Démarrage rapide

Le détail est dans [docs/INSTALLATION.md](docs/INSTALLATION.md).

1. Programmer les quatre cartes avec PlatformIO (un environnement par carte).
2. Lancer le serveur : `cd serveur`, copier `.env.example` en `.env`, puis `docker compose up -d`.
3. Installer Node-RED sur le PC et importer `node-red/flux-mine.json`.
4. Ouvrir Grafana sur http://localhost:3000.

## État d'avancement

| Fonction | État |
|---|---|
| Mesure de l'accélération, du gaz et de la température | Réalisé (valeurs non étalonnées) |
| Bouton SOS et signal de vie toutes les 30 s | Réalisé |
| Localisation par zones avec deux balises | Réalisé |
| Passerelle, JSON sur le port série | Réalisé |
| Node-RED, MQTT, InfluxDB, Grafana, page d'alerte SOS | Réalisé |
| Détection de chute | Non réalisé (perspective) |
| Alarme « contact perdu » (120 s) | À mettre en place |
| Ordre d'évacuation vers le gadget | Partiel (côté serveur et passerelle ; réception à implémenter dans le gadget) |
| Buzzer, mesure de batterie | Non réalisé |

## Limites

Prototype pédagogique : le capteur MQ-4 n'est ni étalonné ni certifié et ne doit pas protéger de vraies personnes. La localisation par RSSI est approximative. La liaison est du LoRa point à point (pas de LoRaWAN, ni chiffrement ni authentification).

## Documentation

- [Rapport de projet (PDF)](docs/Rapport_Protection_travailleur_isole_mine.pdf)
- [Installation pas à pas](docs/INSTALLATION.md)
- [Protocole de communication](docs/PROTOCOLE.md)
