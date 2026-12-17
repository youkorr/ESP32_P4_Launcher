# SHIELD 2017 et PortallPad 0.6.1

Essais non officiels sur la v0.49.0 de Gil. Les ZIP visent uniquement les Tab5 V1 et Waveshare 7B correspondants. Sauvegarder la SD et fusionner les dossiers à la racine sans effacer les autres applications. Redémarrer, accepter la mise à jour et attendre au moins 10 secondes après le retour du menu. Aucun flash du C6.

## Manette

La NVIDIA P2920 (Thunderstrike, 0955:7214) utilise le rapport HID 01. Le décodeur lit au minimum 23 octets, identifiant inclus. Il exclut la génération 2014. Les essais synthétiques ne remplacent pas une capture de la manette réelle.

| Octets depuis zéro | Champs |
|---|---|
| 2 | croix, diagonales comprises |
| 3 | A B X Y L1 R1 L3 R3 |
| 4 bit 0 | Start |
| 9–16 | LX LY RX RY, mots 16 bits little-endian centrés |
| 17 | bit 1 Select, bit 0 Misc, bit 2 Home à confirmer |
| 19–22 | LT RT, L2 R2 à partir de 32768 |

Le bouton central reste à vérifier. Le launcher peut intercepter Home. Aucun ajout pour les vibrations, le micro, les touches multimédias ou la batterie.

- [Pilote Linux NVIDIA](https://github.com/torvalds/linux/blob/master/drivers/hid/hid-nvidia-shield.c)
- [Décodage SDL V104](https://github.com/libsdl-org/SDL/blob/main/src/joystick/hidapi/SDL_hidapi_shield.c)
- [PR réseau 141](https://github.com/giltal/ESP32_P4_Launcher/pull/141)

## Essai

Avec le Wi-Fi connecté et la passerelle Debian arrêtée, ouvrir PortallPad. Photographier le numéro de joueur, les identifiants et les valeurs au repos puis en mouvement. Essayer un câble USB de données, puis séparément le dongle Bluetooth du P4 sans câble de manette. Si les valeurs bougent, vérifier que la passerelle Debian utilise PG_PAD=1 (port 5011) avant de tester le menu RetroArch.

Comparer BASE puis RX6 sur la même carte, même emplacement et même firmware C6. BASE conserve le réseau de Gil. RX6 active le moteur de réception Ortho sur le P4, trois tampons en PSRAM et une chaîne de quatre. Le regroupement des acquittements dépend de la négociation SW_AGGR. Relever trois essais Speedtest par profil et les ACK/s sur 60 secondes de la même scène animée. Noter déconnexions, boutons bloqués et stabilité avec puis sans Bluetooth. Les ACK/s ne mesurent pas directement les images affichées.
