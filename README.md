# Glycémie to Cadence

Ce projet transforme la dernière mesure de glucose disponible dans
LibreLinkUp en valeur de cadence Bluetooth pour Zwift.

![prototype](photos/strava_courbes.png)

```text
LibreLinkUp -- Wi-Fi/HTTPS --> ESP32-C3 -- Bluetooth LE --> Zwift
                                                        cadence = glucose
```

Le projet est prévu pour une carte **ESP32-C3 DevKitM-1** (par exemple une
ESP32-C3 SuperMini). Il n'utilise pas d'écran OLED. Le tapis Decathlon fournit
la vitesse à Zwift ; le périphérique **GLUCOSE POD** fournit la cadence.

> **Important — sécurité des identifiants**
>
> `src/main.cpp` contient uniquement des valeurs de remplacement pour les
> identifiants. Saisissez vos identifiants uniquement dans votre copie locale
> et ne poussez jamais ces modifications sur GitHub. Si d'anciens identifiants
> ont déjà été publiés, renouvelez-les.

> **Avertissement santé**
>
> Ce projet est expérimental et n'est pas un dispositif médical. Il ne doit
> pas être utilisé pour prendre des décisions de traitement ou remplacer
> l'application LibreLinkUp. La cadence affichée par Zwift représente une
> conversion logicielle de la mesure de glucose, pas une cadence physique.

## Matériel et prérequis

- Une carte ESP32-C3 compatible avec le profil PlatformIO
  `esp32-c3-devkitm-1`.
- Un câble USB permettant le transfert de données.
- Un ordinateur avec Visual Studio Code et l'extension **PlatformIO IDE**,
  ou PlatformIO Core installé.
- Un réseau Wi-Fi avec accès à Internet.
- Un compte LibreLinkUp autorisé à consulter les mesures du capteur.
- Zwift sur un appareil prenant en charge les capteurs Bluetooth LE.

![prototype](photos/20261202_182713.jpg)

## Installation et configuration

1. Clonez le dépôt et ouvrez son dossier dans Visual Studio Code :

   ```sh
   git clone <URL_DU_DEPOT>
   cd cadence
   ```

2. Ouvrez le dossier `cadence` dans VS Code. PlatformIO détecte
   `platformio.ini` et installe automatiquement la plateforme ESP32 et les
   bibliothèques nécessaires au premier build :
   - NimBLE-Arduino
   - ArduinoJson
   - U8g2 (déclarée dans la configuration du projet)

3. Dans votre copie locale de `src/main.cpp`, remplacez les valeurs de
   remplacement par vos propres paramètres :
   - `WIFI_SSID` et `WIFI_PASSWORD` : réseau Wi-Fi ;
   - `LIBRE_EMAIL` et `LIBRE_PASSWORD` : compte LibreLinkUp.

   **Ne poussez jamais vos identifiants dans le dépôt.** Ces paramètres sont
   lus directement depuis le code source ; ne commitez pas les modifications
   locales qui les contiennent.

4. Branchez la carte en USB. Dans PlatformIO, sélectionnez l'environnement
   `esp32-c3-devkitm-1`. Si le port série n'est pas détecté, installez le pilote
   USB correspondant à votre carte et sélectionnez le bon port dans
   **PlatformIO: Select Serial Port**.

## Compiler et téléverser

Dans VS Code, utilisez les commandes PlatformIO **Build**, puis **Upload**.
Avec PlatformIO Core, depuis la racine du projet :

```sh
pio run
pio run --target upload
```

Pour ouvrir le moniteur série à 115200 bauds :

```sh
pio device monitor --baud 115200
```

Au démarrage, le moniteur série indique l'état du Wi-Fi, de l'authentification
LibreLinkUp et de la connexion Zwift.

## Appairage avec Zwift

1. Alimentez l'ESP32-C3 et vérifiez dans le moniteur série que le périphérique
   **GLUCOSE POD** est actif.
2. Dans Zwift, recherchez et associez **GLUCOSE POD** comme capteur de
   cadence/capteur de vitesse et cadence (Running Speed and Cadence).
3. Associez séparément le tapis Decathlon pour la vitesse.
4. Lancez une activité. La cadence est envoyée par Bluetooth LE environ une
   fois par seconde lorsque Zwift est connecté.

Le projet utilise le profil Bluetooth **Running Speed and Cadence (RSC)** :
la vitesse envoyée par GLUCOSE POD est nulle et la cadence reprend la valeur
de glucose en mg/dL (par exemple 95 mg/dL devient 95 SPM). Une valeur
supérieure à 255 est plafonnée à 255.

## Fonctionnement et dépannage

- LibreLinkUp est interrogé toutes les 60 secondes ; après une erreur, une
  nouvelle tentative a lieu après 15 secondes.
- Le code détecte la région LibreLinkUp à la connexion.
- Vérifiez le SSID, le mot de passe Wi-Fi et l'accès Internet si le moniteur
  série affiche `Wi-Fi absent`.
- Vérifiez le compte, l'accès aux données partagées et la connexion Internet
  si l'authentification ou la récupération de mesure échoue.
- Si Zwift ne trouve pas le capteur, rapprochez l'ESP32-C3 de l'appareil
  exécutant Zwift, redémarrez GLUCOSE POD et relancez la recherche de capteurs.

Si aucune mesure valide n'est disponible ou si la dernière réponse réussie a
plus de 180 secondes, la valeur de cadence envoyée est 255. Ce comportement
signale une donnée manquante ou trop ancienne ; il ne s'agit pas d'une mesure
de glucose.
