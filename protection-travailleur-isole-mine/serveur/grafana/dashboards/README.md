# Tableau de bord Grafana

Pour sauvegarder ton tableau de bord dans le dépôt :

1. Ouvre le tableau de bord dans Grafana (http://localhost:3000).
2. Clique sur **Share** (ou **Export**), puis **Export > Save to file** (cocher « Export for sharing externally » si proposé).
3. Place le fichier `.json` obtenu dans ce dossier, par exemple `mine-travailleur-isole.json`.

Pour le recharger sur un autre PC : **Dashboards > New > Import**, puis choisir ce fichier et la source de données InfluxDB.
