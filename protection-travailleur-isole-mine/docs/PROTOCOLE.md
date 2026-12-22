# Protocole de communication

## Paramètres radio (identiques sur toutes les cartes)

| Paramètre | Valeur |
|---|---|
| Fréquence | 868 MHz (à confirmer selon la réglementation et la variante de la carte) |
| Facteur d'étalement | SF7 |
| Bande passante | 125 kHz |
| Codage | 4/5 |
| Mot de synchronisation | 0x12 |
| CRC de la charge utile | activé |
| Puissance | 14 dBm (balises et passerelle) ; valeur par défaut de la bibliothèque pour le gadget |

## Trame montante gadget vers passerelle (12 octets)

| Octets | Champ | Détail |
|---|---|---|
| 0 | Type | 0x01 signal de vie, 0x02 alerte, 0x03 SOS, 0x04 acquittement |
| 1 | Identifiant du gadget | |
| 2-3 | Numéro de séquence | octet de poids fort en premier |
| 4 | Zone | 0 hors portée, 1, 2 ou 3 |
| 5-6 | Gaz | sortie du MQ-4 (non étalonnée en ppm) |
| 7 | Température | °C, entier signé (127 = invalide) |
| 8 | État | 0 normal, 4 SOS |
| 9 | Batterie | 255 = non mesurée |
| 10-11 | CRC16 | CRC16-CCITT (polynôme 0x1021, valeur initiale 0xFFFF) sur les octets 0 à 9 |

## Autres trames

| Trame | Longueur | Contenu |
|---|---|---|
| Balise | 5 octets | type 0x20, identifiant, séquence, CRC16 |
| Descendante (ordre) | 7 octets | type 0x10, identifiant cible, code, séquence sur 2 octets, CRC16 |

## Localisation par zones

Moyenne des 4 derniers RSSI par balise ; balise considérée absente après 20 s.

| Situation | Zone |
|---|---|
| Aucune balise entendue | 0 |
| Seule la balise 1 | 1 |
| Seule la balise 2 | 3 |
| Les deux, RSSI(B1) - RSSI(B2) supérieur à 6 dB | 1 |
| Les deux, différence inférieure à -6 dB | 3 |
| Les deux, différence entre -6 et 6 dB | 2 |

## Port série de la passerelle (une ligne JSON par événement)

```
{"event":"rx","type":1,"id":1,"seq":6,"zone":1,"gaz":0,"temp":22,"etat":0,"bat":255,"rssi":-21,"snr":9.0}
{"event":"gateway","uptime_s":30,"rx":1,"crc_err":0,"bad_len":0,"beacons":12,"tx":0}
```

Ordre vers le gadget : écrire `CMD,id,code,seq` sur le port série de la passerelle.

## Topics MQTT

| Topic | Contenu |
|---|---|
| `mine/gadget/{id}/data` | Trame décodée du gadget (JSON) |
| `mine/gadget/{id}/cmd` | Ordre d'évacuation (prévu) |
| `mine/system/status` | État de la passerelle |

## Modèle InfluxDB

Bucket `mine`, mesure `gadget`, étiquettes `id` et `zone`, champs `gaz`, `temp`, `etat`, `rssi`, `snr`, `seq`, `bat`.
