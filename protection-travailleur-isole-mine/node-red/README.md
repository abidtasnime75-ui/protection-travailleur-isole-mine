# Flux Node-RED

`flux-mine.json` contient les trois flux de base :

| Flux | Rôle |
|---|---|
| Flux 1 | Port série de la passerelle vers MQTT (`mine/gadget/id/data`, `mine/system/status`) |
| Flux 2 | MQTT vers InfluxDB (bucket `mine`, mesure `gadget`) |
| Flux 3 | Ordres MQTT (`mine/gadget/id/cmd`) vers la passerelle (`CMD,id,code,seq`) |

## Importer

Node-RED > menu > **Import** > choisir `flux-mine.json`. Il faut ensuite régler :

- le **port COM** de la passerelle (bloc « Passerelle LoRa32 ») ;
- le **jeton InfluxDB** (bloc « InfluxDB (bucket mine) ») : valeur de `INFLUX_TOKEN` dans `serveur/.env`.

Palettes nécessaires : `node-red-node-serialport` et `node-red-contrib-influxdb`.

## Ajouter la version finale (page d'alerte SOS)

La page web d'alerte SOS (routes HTTP `/sos`, `/sos-etat`, `/sos-ack`, `/sos-test`) a été ajoutée dans l'éditeur après ce fichier. Pour la conserver dans le dépôt :

1. Node-RED > menu > **Export** > **all flows** > **Download**.
2. Enregistre le fichier ici sous le nom `flux-mine-final.json`.

Les identifiants (jeton InfluxDB, etc.) ne sont pas inclus dans l'export : ils sont à ressaisir après l'import.
