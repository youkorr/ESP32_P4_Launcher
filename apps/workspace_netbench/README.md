# Workspace / Portall — banc d'essai indépendant (Tab5)

Base exacte Launcher v0.41.1 de Gil, sans changement du firmware. Application
PAPP2 indépendante, pas un remplacement de Workspace. Le binaire Workspace
de NonaSuomy est propriétaire et ses sources ne sont pas disponibles ici.

## Installation
1. Sauvegarder le firmware ESPHome et sa configuration avant tout flash.
   Installer le launcher_m5stack_tab5_full.bin officiel v0.41.1 à 0x0
   seulement si le Launcher n'est pas déjà installé.
2. Préparer la carte SD avec le dossier SDcard officiel. Copier le dossier
   apps/workspace_netbench de l'artefact CI à la racine de la carte (le
   chemin final est /sd/apps/workspace_netbench/workspace_netbench.papp).
3. Connecter le Tab5 et le PC au même LAN. Lancer Workspace NetBench,
   sélectionner I/O SRAM et Start LAN test. Lire l'IP affichée.
4. Sur Windows PowerShell, dans le dossier contenant le script:
   python workspace_netbench.py bench IP_DU_TAB5
   Relancer l'application pour chaque mesure. Faire 3 essais SRAM, puis
   3 PSRAM; garder le JSON et les minima RAM affichés / logs.
5. Pour simuler le faible débit:
   python workspace_netbench.py bench IP_DU_TAB5 --mib 1 --cap 1.5
   Répéter avec --cap 1.2. Le débit est limité côté PC et non dans le SPI.
   Les résultats du PC incluent les acquittements applicatifs; le TX affiché
   par le PAPP mesure seulement l'envoi vers la pile, pas le débit livré.

## Diagnostic v0.1.1
Mettre à jour le PAPP et le script PC ensemble. Commencer par `--kib 16`, puis
`--kib 64`, `--kib 256` et `--mib 1` avec un nouveau Start à chaque essai.
L'écran montre RX/TX en KiB, le total attendu et les timeouts, même en cas d'échec.
Le transfert utilise des appels de 2 KiB et cède brièvement la main tous les 16 KiB.
Un appel sans progression pendant 12 s est arrêté avec son code PAPP. Le timeout
PC est de 25 s. Les petits essais sont des diagnostics, pas des benchmarks de débit.
Les minima mémoire sont échantillonnés avant et après le transfert réussi et
ne sont pas un minimum continu. Le code 0 en erreur de lecture indique EOF.

## Comparaison graphique v0.1.2
Le script PC v0.1.1 reste compatible. Sélectionner SRAM et UI LIVE, puis
Start LAN test et attendre l'adresse. Faire trois essais `--kib 64`.
Sélectionner ensuite UI FROZEN (même SRAM, même taille), Start LAN test,
attendre `Ready - display frozen until result`, puis refaire trois essais.
En mode FROZEN, le PAPP ne redessine plus l'écran après l'ouverture du serveur
jusqu'au résultat; le tactile Cancel et la boucle de contrôle restent actifs.
Les compteurs finaux sont affichés après le test. Le scanout matériel, les tâches
firmware et le réseau restent actifs. Aucun autre paramètre TCP n'est modifié.
Comparer aussi un ping PC vers le Tab5 au repos et pendant les essais.

## Essai réel Workspace
Installer Workspace depuis le Store du Launcher. Faire d'abord un essai
direct sur un serveur VNC déjà accessible. Pour limiter son trafic TCP:
   python workspace_netbench.py relay --bind IP_DU_PC --target IP_DU_SERVEUR_VNC --target-port 5900 --port 5901 --cap 1.5
Configurer Workspace pour joindre IP_DU_PC:5901. Comparer à la connexion
directe (même scène, même encodage, 60 s chacun): écran fixe, défilement,
puis vidéo. Noter FPS observés, délai tactile, stabilité et octets du relais.
Le proxy ne transforme pas VNC en Portall et ne simule pas la contention SPI,
les IRQ ni le DMA; il ne rajoute pas de délai réseau artificiel. Il plafonne
chaque direction séparément. Ne pas exposer sur Internet; LAN de test
uniquement, pare-feu limité au Tab5, serveur VNC authentifié.

## Limites
Le Tab5 utilise SDIO 4 bits et non le SPI de l'autre carte. Aucun CPU/FPS
matériel n'est mesuré par ce PAPP; il faudra des mesures firmware/Workspace
et le code source autorisé de l'application pour les optimisations.
Le diagnostic n'ouvre un port TCP que pendant un essai explicite, accepte
un seul client et des données de test bornées (16/64/256 KiB ou 1/4 MiB), puis le ferme.
Pas de changement de Portall, de Gil, ni du pilote réseau.
