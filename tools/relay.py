"""Relais reseau botw-coop (cote hote).

Chaque instance du jeu (plugin) s'y connecte en TCP. Le relais attribue un
identifiant de joueur et retransmet aux autres joueurs chaque ligne recue.

Protocole (lignes ASCII terminees par \\n) :
  relais -> client : HELLO <id> <version> <defi>  a la connexion (version du protocole du relais,
                                           defi de 16 caracteres hexadecimaux tire au hasard)
                     WELCOME               reponse au defi acceptee : le jeu entre dans la session
                     RULE FF <0|1>         meteen na WELCOME : elkaar raken uit of aan (--friendly-fire, keuze van de host)
                     DENY                  mauvais mot de passe : le relais ferme la liaison
                     REFUSE <version>      jeu d'une autre version : le relais ferme la liaison
                     MTX <id> <12 floats> <etat> <scene>  matrice 3x4 de l'acteur, animation et scene
                     TIME <id> <heure> <jours> <meteo> [minuteur de lune de sang]
                     FLAG <id> <hachage hex> 1   drapeau partage a 1 (id 0 = memoire du serveur)
                     FLAGR <id> <hachage hex> 1  idem, drapeau remis a zero par le jeu a la lune de sang
                     STATEEND <n>          fin de l'etat complet demande par STATE
                     BYE <id>              un autre joueur s'est deconnecte
  HELLO heeft een 5e veld : de modversie van de host ("-" : onbekend) ; oudere spelen negeren het.
  launcher -> relais : MOD <modversie>  bij het testen van de verbinding ; komt als MODVERSION in het logboek.
  client -> relais : VER <version>         premiere ligne d'un jeu : sa version du protocole
                     AUTH <empreinte>      apres HELLO : SHA-256 hexadecimal de (defi + mot de passe)
                     MTX <12 floats> <etat> <scene> | TIME ... | FLAG <hachage hex> 1
                     FLAGL <hachage hex> 1     voorwerp dat vanzelf terugkomt : doorgeven, een kwartier onthouden
                     FLAGR <hachage hex> 1|0   drapeau « lune de sang » passe a 1 / revenu a 0
                     STATE                 demande l'etat complet (drapeaux connus du serveur)
                     PILOT                 outil de test : rend son identifiant de joueur
                                           (avec un mot de passe : apres AUTH, voir plus bas)

Identifiants : le plus petit libre (1, 2, ...) ; un joueur qui revient retrouve
en general le sien. Essais automatiques : tools/test_relay.py.

Heure : le serveur tient l'heure de la session (jours * 360 + heure). Elle ne recule
jamais ; le joueur le plus avance la fait avancer, un joueur dont le jeu est en
pause (menu, message) n'est pas ecoute et sera recale a son retour.

Le relais est aussi le serveur d'etat de la session : il retient tous les
drapeaux partages deja mis a 1 (ils ne repassent jamais a 0, decision D6), ne
retransmet un drapeau que la premiere fois qu'il le voit, et renvoie l'ensemble
a tout joueur qui le demande (arrivee, reconnexion, chargement de sauvegarde).
Avec --state fichier.json, cette memoire survit a un redemarrage du serveur.

Ecoute sur 127.0.0.1 par defaut. Pour jouer en LAN, passer --host avec l'adresse
LAN du PC hote (jamais d'exposition a Internet : pas de redirection de port). Plusieurs adresses
separees par des virgules : par exemple l'adresse LAN et celle d'un VPN prive (Tailscale, ZeroTier).

Version : un jeu doit annoncer VER <n> avant tout etat ; une autre version, ou un etat
envoye sans VER (plugin plus ancien), est refuse (REFUSE) et la liaison fermee. Les
outils de test (PILOT, PAD) n'annoncent pas de version.

Mot de passe de session : --password <texte> (ou la variable d'environnement COOP_PASSWORD).
Le mot de passe ne passe jamais sur le reseau : chaque client recoit un defi neuf dans HELLO
et repond AUTH SHA-256(defi + mot de passe). Avec un mot de passe, tout client (jeu ou outil
de test) doit repondre juste avant toute autre ligne que VER, sinon DENY et liaison fermee.
Sans mot de passe, AUTH est accepte quelle que soit l'empreinte, et facultatif.

Essai de latence : --lag <ms> retarde chaque ligne envoyee par le relais (--jitter <ms>
en plus, au hasard), dans l'ordre d'envoi de chaque joueur.

Arret par le lanceur : --shutdown-stdin ou BOTW_COOP_SHUTDOWN_STDIN=1 active la
commande SHUTDOWN sur l'entree standard. Le relais sauvegarde avant de quitter.

Usage : python tools/relay.py [--host 127.0.0.1] [--port 47800] [--log fichier] [--state fichier.json]
                              [--password texte] [--lag ms] [--jitter ms]
                              [--handshake-timeout secondes] [--shutdown-stdin]
"""
import argparse
import collections
import datetime
import hashlib
import hmac
import json
import math
import os
import random
import re
import secrets
import selectors
import signal
import socket
import sys
import threading
import time
import zlib

try:
    from relay_ruta import RutaTelemetry
except ModuleNotFoundError as exc:
    if exc.name != "relay_ruta":
        raise
    RutaTelemetry = None  # seul relay.py est copié dans la distribution

def _load_ledger_module():
    # Le launcher lance « python -I relay.py » : le mode isolé n'ajoute pas le dossier du script aux chemins
    # d'import. Le module voisin est donc chargé par son chemin.
    import importlib.util
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "coop_ledger.py")
    if not os.path.exists(path):
        return None  # journal des transferts absent : chemin GDRP / GPCK / GIFT seul
    spec = importlib.util.spec_from_file_location("coop_ledger", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


coop_ledger = _load_ledger_module()

# Version du protocole : a changer en meme temps que coop::protocol::Version
# (plugin/overlay/source/program/protocol.hpp) ; tools/test_relay.py compare les deux.
# 2 : GIFT porte le bonus de l'arme ; 3 : TIME porte le climat ; 4 : defi et mot de passe (AUTH, WELCOME, DENY)
# 5 : EAS porte le creneau de la sequence ; 6 : MTX porte l'animation et la scene (obligatoires).
# 7 : BOMB, ICE et FIRE portent la scene de l'objet.
PROTOCOL_VERSION = 7


def read_mod_version():
    """Modversie (VERSION in de map boven scripts, zo legt de launcher haar neer) ; "-" als die er niet is."""
    try:
        with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "VERSION"), encoding="utf-8-sig") as f:
            text = f.read(200).strip()
    except (OSError, ValueError):
        return "-"
    return text if valid_mod_version(text) else "-"


def valid_mod_version(text):
    return re.fullmatch(r"[A-Za-z0-9._-]{1,40}", text) is not None


# Octets recus sans fin de ligne au-dela desquels un client est deconnecte (la plus longue ligne
# du protocole, EMTX, fait ~200 octets ; un paquet de drapeaux arrive en plusieurs lignes).
MAX_PENDING = 64 * 1024
# Ligne la plus longue acceptee (octets, sans la fin de ligne) ; au-dela, ou avec un octet non ASCII, elle est
# ignoree : sinon un caractere non ASCII faisait planter l'envoi (UnicodeEncodeError), et une ligne longue
# retransmise depassait le tampon de 512 octets du plugin (audit Codex 2026-11-16).
MAX_LINE = 400
# Files d'envoi (retard compris), connexions et memoires alimentees par le reseau.
MAX_OUTPUT = 1024 * 1024
WRITE_BATCH = 64 * 1024
MAX_CLIENTS = 16
# Par adresse : deux jeux sur le meme PC, le pilote des essais, le bouton « Tester » du launcher... (8, large).
MAX_CLIENTS_PER_IP = 8
HANDSHAKE_TIMEOUT = 10.0
MAX_FLAGS = 200000
# Beloningen van queststappen (QRWD) : er zijn 627 stappen ; soort 0 zwaard, 1 boog, 2 pijl, 3 schild, 7 materiaal.
MAX_QUEST_REWARDS = 700
MAX_REWARDS_PER_STEP = 8
QUEST_REWARD_KINDS = ("0", "1", "2", "3", "7")
# BEGIN build_terminal_links.py
TOWER_TERMINALS = frozenset(int(h, 16) for h in (
        "0bd12257 101821ea 1e77c904 3beeebf9 4fbfcaea 51d81fcf 7445a13c 74670519 94ca077c b667bea9 b8b2f5a3 "
        "c9f6e36c dc82c2be e2d863ed e2df3083 e583708d"
    ).split())
BEAST_FLAGS = {   # vlag van de quest, vlag van het bevrijde Beest -> alles in dat Beest
    (0xecd6fd3d, 0x39d2bcdf): frozenset(int(h, 16) for h in (  # Wind
        "00b59db4 1064dd9e 1951b40e 214f5483 2b904d16 3e0705af 4beb4635 522c9804 6d4a2756 6e0eeb0c 6e7c304a "
        "7693890b 7f8db614 814048a3 8e1c9b59 97c47b4d a9052bb4 b8460539 e684e7ae ec9664be f12238cd f89e7227"
    ).split()),
    (0x6327eaab, 0xb742dd6c): frozenset(int(h, 16) for h in (  # Water
        "15da6f8c 185bf038 1cc64a4e 38655b19 41ac752f 499f908d 4de95921 4f23bd9c 6b7025ae 6f69f463 7133d21a "
        "7d7476b8 86ed4fbc ba2edb7f bdae46f2 f29845a5"
    ).split()),
    (0xdc8b830f, 0x4007e1ee): frozenset(int(h, 16) for h in (  # Fire
        "05dc4a3e 09b1bd5f 0b23bea6 1c4a8bfc 2a5524c4 2dccf457 2f1a9a25 3328e108 3741659e 38cf0d9d 5baaabe6 "
        "5cff608c 5fd915f4 7107eb73 754f20e3 85470cec 970f1385 97c6988d b86d44c0 e3100f86 e8b810d2 ec784695 "
        "f027f9eb f23aaae0 fe5495f8"
    ).split()),
    (0x55c43d86, 0x18d100e9): frozenset(int(h, 16) for h in (  # Electric
        "1248d683 19cbbca0 1c18a5e1 371a1071 401d20e7 48ca6686 4e6eb48d 5b73fb3f 8541eb7d 8b945625 8d57be26 "
        "9b04e259 9f00fbe4 b0cbc802 cd41f1fe d914715d deae48be dfd13e6a e7850d13 f32013b7"
    ).split()),
}
# EINDE build_terminal_links.py


def misplaced_flag(h, flags):
    """Een vlag die niet bij deze partij kan horen : het voetstuk van een toren (volgt de toren, elke plugin zet het zelf),
    of iets in een Goddelijk Beest waarvan de quest nog niet loopt. Zulke vlaggen kwamen uit een oude wereld van een speler."""
    return h in TOWER_TERMINALS or any(h in inside and not flags.intersection(gates) for gates, inside in BEAST_FLAGS.items())


# Gedeelde rupees (plugin rupees.hpp) : een portemonnee voor alle spelers, bewaard in de state-JSON ("rupees").
#   RUPJ <stand> [volgnr] : binnenkomst ; geen portemonnee -> totaal = stand, anders max(totaal, stand).
#     Was de stand eerder al het gedeelde totaal, dan is het een oudere save : het totaal van nu telt, anders kwam uitgegeven
#     geld terug (vraag van de speler, 22-12-2026). Een onbekende hogere stand is zelf verdiend en telt wel.
#     Alleen de eerste RUPJ van een verbinding ; een latere (doodgegaan, save geladen) laat het totaal staan.
#   RUP <delta> [volgnr]  : verandering ; totaal = begrensd(totaal + delta, 0, MAX_RUPEES), |delta| <= MAX_RUPEES.
#   RUPT <totaal> <ack>   : naar iedereen die binnen is (en de afzender) ; ack = laatste volgnr van die ontvanger.
MAX_RUPEES = 999999
MAX_RUPEE_TOTALS = 5000  # zoveel eerdere totalen onthouden
MAX_MOON_FLAGS = 200000
# Bloedmaan : de timer valt terug naar (bijna) 0 ; een kleinere daling is een geladen save.
MOON_DROP = 100.0
MOON_FRESH = 360.0
MOON_FULL = 2000.0    # het spel geeft een bloedmaan na zeven dagen (7 x 360) ; lager : een oudere save geladen
MAX_MOON_TIMER = 100000.0  # zelfde grens als de plugin (SetBloodMoonTimerField)
MAX_WEATHER = 1000  # weer en klimaat : kleine nummers
# FLAGR 0 en de gedaalde timer van dezelfde bloedmaan liggen hooguit zo ver uit elkaar (seconden).
MOON_WINDOW_S = 60.0
MAX_ABSENT_WORLDS = 32
# Morts des Fleaux du chateau (IsHyruleCastlePGanon{Wind,Water,Fire,Electric}Dead). Le flux HyruleCastle du jeu
# recree au chargement le Fleau dont ce drapeau etait a 0 dans la sauvegarde ; rejoue par l'etat complet apres
# un Game Over, il faisait creer aussi le Fleau suivant (deux Fleaux a la fois, NOTES 6.90). Ces drapeaux sont
# retransmis en direct aux joueurs presents (mort vue chez les deux), mais ni gardes ni rejoues.
SESSION_FLAGS = frozenset((0x9f4122f3, 0x2b707a3c, 0x6624f816, 0x1feddb13))
# Les Fleaux du chateau et la Bete utilisent encore LIFE, dont la valeur 0 declenche
# leur mort dans le jeu receveur. Garder leurs PV au relais rejouerait cette mort au chargement.
LIVE_BOSS_LIFE = frozenset((0xd6e23967, 0x3c8a1e17, 0x1a4839f9, 0xf0201e89, 0x9b3e2eff))
MAX_LIVES = 20000
WPN_SLOTS = 8  # zes wapens, de Sheikah Slate en de pijl op de boog (plugin weapons.hpp)
BOMB_SLOTS = 2  # bombe ronde, bombe cube (plugin, bombs.hpp)
# Arbitrage du role des ennemis (NOTES 6.00) ; reglages choisis, alignes sur le plugin (enemy_life.cpp :
# PosHysteresis 2 m, PosStaleFrames ~3 s, envoi au moins une fois par seconde).
LEASE_FRESH = 3.0     # s : une distance plus vieille ne compte plus
LEASE_MARGIN = 2.0    # m : l'autre doit etre plus pres de 2 m pour prendre la main
LEASE_MARGIN_FAR = 0.15  # ... en minstens dit deel van de afstand van wie nu leidt. Sessie 22-12-2026 : 102 van de eerste 200
                      # wissels waren "dichterbij", vaak op 80 m met 3 m verschil ; met 15 % blijven er daar 13 van over
LEASE_RESEND = 1.0    # s : rappel du bail de chaque ennemi annonce
LEASE_FORGET = 10.0   # s : ennemi oublie sans nouvelle distance
LEASE_SILENT = 1.0    # s : zonder pose (laadscherm, haperende lijn) telt een speler niet meer als bezig (poses : 10 per seconde)
ENCOUNTER_FRESH = 3.0  # s : presence d'un joueur dans une rencontre commune (ENC chaque seconde)
LEASE_HOLD_FAR = 5.0  # s : hetzelfde voor een vijand die nergens mee vecht en voor iedereen verder dan AGGRO_SHARE weg is
LEASE_HOLD = 1.5      # s : un bail donne reste au moins ce temps a son proprietaire s'il donne des nouvelles
                      # (NOTES 6.10 : Gardien volant, la main changeait plusieurs fois par seconde)
MAX_LEASES = 4096     # borne de memoire (un client ne peut pas la faire grossir sans fin)
# Vah Naboris : twee etiketten draaien dezelfde vloer ; alleen de nieuwste stand van de twee telt.
BEAST_TWINS = {0x49be5a89: 0x661bdf64, 0x661bdf64: 0x49be5a89}
# Wat er in de gezamenlijke wereld niet meer staat : omgehakte bomen (TREE) en kapotte voorwerpen (ODEL ... 1). Blijft weg
# voor allebei, ook na doodgaan, laden of een herstart van de relay (--state), en wordt bij elke STATE opnieuw gegeven.
# Gewist bij een bloedmaan, zoals het spel zelf dan alles terugzet. Voorwerpen in een schrijn of Goddelijk Beest gelden
# zolang er iemand binnen is : komt een speler daar alleen in, dan zet het spel de zaal terug en begint de lijst opnieuw.
MAX_GONE = 2048       # per lijst, zelfde grens als de plugin (world_list.hpp) ; vol : de oudste gaat eruit
GONE_RADIUS = 1500.0  # m : verder weg heeft het spel van die speler het gebied zeker losgelaten
GONE_LEFT_S = 120.0   # zo lang telt iemand die wegviel nog mee
OPEN_WORLD = "MainField"
# Aangestoken vuren : alleen in het geheugen, met een vervaltijd, want een vuur kan uitregenen zonder bericht.
MAX_FIRES = 24        # niet meer dan de wachtrij van de plugin (torches.hpp)
FIRE_LIFETIME = 300.0
# FLAGL : gepakte of kapotte spullen die het spel vanzelf laat terugkomen. Kort onthouden, voor wie net doodging of laadt.
MAX_PICKED = 512
PICKED_LIFETIME = 900.0
MAX_FALL_DIRECTION = 1000.0
GONE_CLEAR = "TREE 0 0 0 0 0\nODEL 0 0\n"
MAX_BEAST_ANGLES = 16  # bewaarde standen van Goddelijke Beesten (DROT) : grens tegen een foute client
LEASE_FIRST = 0.3     # s : zien beide spelers een vijand tegelijk, dan beslist niet wie toevallig het eerst meldde : zo lang
                      # na de allereerste toewijzing geldt LEASE_HOLD nog niet
LEASE_WARP_HOLD = 20.0  # s : main gardee apres « Warp_Disappear » du proprietaire, jusqu'a l'animation suivante
                        # (essai aim2 : reapparition 6 a 17 s plus tard)
# Op wie is een vijand boos ? De AI van een vijand ziet alleen de Link van het spel dat hem leidt : wie de leiding heeft,
# is het doelwit. Keuze van de gebruiker (22-12-2026) : sloeg een speler hem, dan blijft hij bij die speler ; sloegen
# beiden hem, dan vecht hij met beiden en verdeelt hij zijn aanvallen (aggro_choice).
#   EWNT <hash> <reeks> <slot> <zware baas 0/1> : wat de eigen AI van de volgende speler nu wilde doen ; niet doorgegeven.
#   Van de leider zeggen zijn EAS-berichten hetzelfde. Zonder EWNT (oudere plugin) geldt vooral de afstand, zoals vroeger.
#   CAP WANT 1 : deze plugin stuurt EWNT, dus zwijgen betekent "niets gezien" en niet "weet het niet".
AGGRO_HIT = 20.0      # s : zo lang telt een klap als "kort geleden"
AGGRO_KNOWN = 20.0    # s : zo lang geldt "gezien" of "in gevecht" zonder nieuw teken ; daarna onbekend
AGGRO_CALM = 5.0      # s : pas rustig als er na een rustige reeks zo lang geen teken van strijd komt
AGGRO_TAKE = 40.0     # m : van zo ver kan een klap of "gezien" de vijand nog naar zich toe trekken
AGGRO_FAR = 50.0      # m : een doelwit dat verder weg is, houdt de vijand niet meer vast
AGGRO_SHARE = 20.0    # m : binnen deze afstand verdeelt hij zijn aanvallen over beide spelers
AGGRO_TURN_MAX = 12.0  # s : beurt voorbij, ook zonder aanval (hij kan er bijvoorbeeld niet bij)
AGGRO_PAUSE = 0.6     # s : zo lang geen nieuwe aanval, dan is de combo voorbij
AGGRO_ATTACK_MAX = 5.0  # s : langer houdt een aanval de leiding niet vast
AGGRO_ATTACK_LONG = {"Attack_Tornado": 25.0, "BigFireBall": 25.0}  # Plaag van het Vuur : ongeveer 20 en 9 s gemeten
AGGRO_FIGHT = (4.0, 4.0)  # tijdens een gevecht : minstens zo lang bij dezelfde speler (s), marge in afstand (m)
AGGRO_BOSS = (6.0, 5.0)   # zelfde voor een zware baas (plugin aggro_rules.hpp)
# Eerste regel die past ; een naam die nergens past ("Run", "Turn", "Walk", "Wait"...) verandert niets. "Wait" staat er
# met opzet niet bij : Lynels, Guardians en Plagen spelen die midden in een gevecht. Bron : logboeken van alle proeven.
AGGRO_RULES = tuple((kind, re.compile(names)) for kind, names in (
    ("gevecht", r"AttackWait\w*|Battle\w*|Wait_Battle|DrawWeapon|Howl|FireBallWait|ArrowReload|Rebound"),
    ("aanval", r"\w*Attack\w*|GrabAndShoot|ArrowDraw|ArrowShoot|FireBall|BigFireBall|BeamSmall|Throw_Ice_Bullet|Thunder"),
    ("gezien", r"Notice|SwimNotice|Find|Angry|ViewTerror|WaitThreat|BlownOff\w*|\w*Damage\w*"),
    ("rustig", r"Search\w*|Squat|Sleep|ShallowSleep|Talk\w*|Listen\w*|Dance\w*|Signal\w*"),
))
CALM, SEEN, FIGHT = 0, 1, 2
STATE_INTERVAL = 0.25
STATE_BATCH = 100
STATE_SAVE_TICKS = 20
SAVE_RETRY = 0.5             # s, na een bezet geheugenbestand
SAVE_FAILURES_LOGGED = 6


def auth_digest(challenge, password):
    """Reponse attendue au defi : SHA-256 hexadecimal de (defi + mot de passe), en UTF-8."""
    return hashlib.sha256((challenge + password).encode("utf-8")).hexdigest()


# Messages d'etat retransmis tels quels aux autres joueurs : nom -> nombre de valeurs.
#   MTX : matrice 3x4 de l'acteur du joueur (rotation + translation), animation et scene (MainField ou type/nom).
#   POS : ancienne forme (position seule), gardee pour les outils de test.
#   TIME : etat du monde (heure 0..360, nombre de jours, meteo).
#   FLAG : drapeau definitif passe a 1.
#   FLAGR : drapeau que le jeu remet a zero a chaque lune de sang (ennemi tue...) ;
#           valeur 1 = passe a 1, valeur 0 = revenu a 0 chez ce joueur.
#   LIFE : points de vie d'un ennemi de carte (hachage d'objet, vie) apres un coup ;
#          retransmis avec leur carte et gardes en memoire vive pour STATE.
#   EMTX : position d'un ennemi de carte (hachage d'objet, distance de l'emetteur, matrice
#          3x4), retransmise telle quelle ; le plugin decide qui fait foi.
#   HP : coeurs du joueur (vie et maximum, en quarts de coeur), retransmis tels quels.
#   GEAR : armure portee (CRC32 hexadecimal des noms de pieces tete, torse, jambes ; 0 = rien),
#          retransmise telle quelle, une fois par seconde.
#   WPN : objet porte (emplacement, CRC32 du nom, matrice 3x4 dans le repere du joueur),
#         retransmis tel quel ; 10 par seconde par objet porte.
#   SAVED : le joueur vient d'etre releve par le partenaire (distance en metres), retransmis tel quel. Bij de redder
#           loopt dan RESCUE_DELAY seconden een klok : RCLK <id van de redder> <resterende seconden, 0 = kan redden>,
#           aan iedereen, ook bij binnenkomst (de relay is de waarheid ; herladen of opnieuw verbinden zet niets terug).
#   GIFT : arme donnee au partenaire (nom de l'acteur, durabilite), retransmise telle quelle.
#   MEAL : soin d'un repas mange par le joueur (quarts de coeur), retransmis tel quel.
#   EAS : animation demarree par un ennemi de carte chez le joueur qui fait foi (hachage d'objet,
#         nom de la sequence, creneau 0 ou 1), retransmise telle quelle ; l'autre la rejoue sur sa copie,
#         dans le meme creneau.
#   ACT : action ponctuelle du joueur (code d'attaque, de tir, de saut, de parade ; anim_state.hpp),
#         retransmise telle quelle : le Link du partenaire la joue.
#   DEMO : cinematique demarree chez un joueur (evenement, point d'entree), retransmise telle quelle ;
#          l'autre la rejoue s'il est proche, sinon il voit un bandeau.
#   TALK : conversation de PNJ engagee chez un joueur (flowchart, point d'entree), retransmise telle quelle ;
#          l'autre voit un bandeau, aucun evenement n'est rejoue chez lui (dialogue.cpp). Jamais gardee dans
#          l'etat. Un plugin plus ancien l'ignore (pas de changement de version).
#   TLINE : identifiants locaux d'une replique de la boite principale, ou '-' '-' en fin de conversation.
#   TREAD : progression du texte (sur 1000), pour la replique TLINE active et la meme visite.
#           Visite, initiateur, conversation et page bornent la retransmission. Aucun texte n'est envoye.
#   DROT : inclinaison d'une Creature divine (HashId de l'acteur DungeonRotateTag*, angle en radians),
#          retransmise telle quelle ; l'autre fait pivoter sa Creature jusqu'a cet angle. Un plugin plus
#          ancien ignore cette ligne (pas de changement de version).
#   EDST : distance a un ennemi de carte du joueur qui suit la copie de l'autre (hachage d'objet, metres),
#          retransmise telle quelle ; sans elle, chacun comparait sa distance a une distance perimee de
#          l'autre et les deux pouvaient se suivre l'un l'autre (NOTES 5.91). Ignoree par un plugin plus ancien.
#   GDRP : objet lache au sol (numero hexadecimal donne par l'emetteur, nom d'acteur, position, durabilite),
#          retransmis tel quel ; l'autre cree le meme objet au meme endroit (NOTES 5.95).
#   GPCK : objet partage ramasse (numero, joueur qui l'avait lache), retransmis tel quel ; l'autre retire
#          sa copie. Les deux sont ignores par un plugin plus ancien.
#   BOMB : bombe de la tablette (emplacement 0 ronde / 1 cube, type 0 aucune .. 4, numero de la bombe chez
#          l'emetteur, matrice 3x4 monde, 1 si la bombe explose, cle de la scene), retransmise dans la meme scene.
STATE_FIELDS = {"MTX": 14, "POS": 3, "TIME": 3, "FLAG": 2, "FLAGR": 2, "FLAGL": 2, "LIFE": 2, "EMTX": 14, "HP": 2, "GEAR": 3,
                "WPN": 14, "SAVED": 1, "GIFT": 2, "MEAL": 1, "EAS": 2, "DEMO": 2, "TALK": 2, "ACT": 1, "DROT": 2,
                "EDST": 2, "GDRP": 6, "GPCK": 2, "BOMB": 17, "FIRE": 5, "GRAS": 8, "BRND": 5, "CAMP": 7, "ICE": 16, "ICEX": 4, "SWST": 2, "ODEL": 1, "TREE": 4, "TRNK": 1, "TRCH": 1, "TROF": 1, "GYRO": 10, "SWAI": 3, "KAGO": 1, "HROT": 4,
                "MPIN": 6, "MSTP": 5, "PVP": 2, "ARMR": 1, "KITM": 1, "QRWD": 5, "TPQ": 1, "TPR": 1, "TPH": 3,
                "GIVE": 7, "GIVK": 6, "GIVR": 3, "GIVD": 3, "VEH": 13, "HORS": 17, "VPRK": 14, "HPRK": 18}
#   EHLT : 1 = de wereld van deze speler staat stil (menu, tussenfilm, game over), 0 = loopt weer. Alleen voor de
#          leiding over vijanden (lease_stopped) ; niet doorgegeven. Een oudere relay negeert het.
#   VEH : voertuig onder de speler (soort 0 geen / 1 motor, matrix 3x4 in zijn referentiekader ; plugin vehicle.hpp),
#         zoals WPN doorgegeven. Een oudere plugin negeert het.
#   HORS : paard onder de speler (lijf 0 = geen, vacht, manen, zadel, teugels, dan als bij VEH ; plugin horse.hpp).
#   VPRK : geparkeerde motor van de speler (soort 1 motor / 0 weg, matrix 3x4 in de wereld, scene ; plugin vehicle.hpp),
#          alleen in dezelfde scene doorgegeven. Een oudere plugin negeert het.
#   HPRK : achtergelaten paard (uiterlijk als bij HORS, wereldmatrix, scene ; plugin horse.hpp), net zo doorgegeven.
HORSE_LOOK = (6, 62, 12, 11, 10)  # aantal waarden voor lijf, vacht, manen, zadel, teugels (plugin horse.hpp)
PARKED_POS = 20000.0  # grootste wereldplek die de plugin aanneemt (SaneMtx)
#   GIVE : snel geven (plugin transfers.cpp) : volgnummer, type (0 zwaard, 1 boog, 2 pijl, 3 schild, 7 materiaal,
#          8 voedsel, 4 5 6 kleding), actornaam, aantal 1..999, duurzaamheid (wapens) of kleur 0..15 (kleding), bonus (hex,
#          waarde) ;
#   GIVK : vlak voor de GIVE van een gekookt gerecht (Item_Cook_*) : hetzelfde volgnummer, kwarten, duur, prijs, effect
#          (-1 geen), sterkte, dan 0 tot 5 ingredienten ;
#   GIVR : antwoord van de ontvanger (gever, volgnummer, 1 ja / 0 nee) ; GIVD : besluit van de gever (volgnummer,
#          ontvanger of 0, 1 = voor jou / 0 = verlopen). Doorgegeven met het id van de afzender ; een oudere plugin
#          negeert ze ; het voorwerp blijft dan bij de gever en het aanbod vervalt na 60 s.
GIVE_TYPES = {"0", "1", "2", "3", "4", "5", "6", "7", "8"}
GIVE_EQUIPMENT = {"0", "1", "3"}
GIVE_ARMOR = {"4", "5", "6"}
GIVE_COOK_MAX = (1000, 100000, 100000, 100, 10000)  # kwarten, duur, prijs, effect, sterkte (plugin ValidCook)
#   TPQ : verzoek om te teleporteren (1 = tpa : ik naar jou, 2 = tpahere : jij naar mij, plugin tpa.hpp) ;
#   TPR : antwoord (1 ja / 0 nee). Retransmis tels quels ; ignores par un plugin plus ancien. TPR 0 van de vrager
#         zelf = vraag ingetrokken (plugin tpa.cpp). Een TPQ die binnen TPQ_REPEAT_S na een gelijke TPQ van dezelfde
#         speler komt, wordt niet doorgegeven (dubbel verzonden ; anders zag de ander de vraag meerdere keren).
#   TPH : <stick 0..2> <0 begonnen | 1 te kort | 2 lang genoeg | 3 vraag in beeld> <ms>, alleen voor de logboeken.
TPQ_REPEAT_S = 2.0
RESCUE_DELAY = 120.0   # na een redding kan de redder zo lang niemand redden (seconden)
#   PVP : coup porte au partenaire (genre 1 arme / 2 fleche / 3 arme jetee, retenus sans --friendly-fire 1 ; genre 4
#         rocher ou caisse qui tombe, toujours transmis ; attaque 1..400 en quarts de coeur avant
#         defense ; plugin pvp.hpp), retransmis tel quel ; l'autre retire les degats moins sa defense.
#   ARMR : piece d'armure de base obtenue par un joueur (nom d'acteur Armor_*, plugin item_share.hpp), retransmise ;
#          l'autre la recoit s'il n'a aucune version de cette piece. Ignores par un plugin plus ancien.
#   KITM : uniek sleutelvoorwerp dat een speler kreeg (actornaam Obj_*, plugin item_share_rules.hpp) ; de ander krijgt het ook,
#          als hij het nog niet heeft. Een oudere plugin negeert het.
#   QRWD : beloning uit een quest (vlag van de queststap, actornaam, soort in de tas, duurzaamheid, aantal ; plugin
#          quest_share.hpp). Bewaard bij de vlag en na de vlaggen van STATE meegestuurd : wie de stap later krijgt, krijgt
#          ook de beloning. De eerste speler die een stap doet bepaalt haar. Een oudere plugin negeert het.
#   MPIN : punaise de la carte (couleur 0..4, 1 posee / 0 retiree, position, 1 = etat de connexion) ; MSTP : tampon
#          de la carte (0 pose / 1 retire, icone 27..36, position). Retransmis tels quels a l'autre (plugin
#          map_share.hpp) ; ignores par un plugin plus ancien.
#   KAGO : Revali (1), Urbosa (2), bouclier de Daruk (3 = éteint, 4..6 = 1..3 charges).
#   SWAI : interrupteur a IA On/Off (cristal, cible, minuterie ; HashId hexadecimal, 1 actif / 0 inactif, version
#          entiere > 0 = numero de changement x 256 + joueur auteur ; plugin switch_ai.hpp, NOTES 6.35), retransmis tel
#          quel ; l'autre met le meme interrupteur dans le meme etat si la version est plus recente que la sienne.
#   GYRO : plateau gyroscopique incline chez un joueur (HashId hexadecimal, rotation 3x3 par lignes ; plugin gyro.hpp,
#          NOTES 6.31), retransmis tel quel ; l'autre incline le meme plateau. Ignore par un plugin plus ancien.
#   TRCH / TROF : allumage / extinction d'une torche d'enigme (HashId hexadecimal non nul).
#                 Un ancien plugin ignore TROF et continue de recevoir TRCH.
#                 TRCH kan een 1 extra hebben : houtvuur of vuurstandaard, onthouden voor wie later komt (MAX_FIRES).
#   TREE : omgehakte boom (HashId hexadecimaal, valrichting x y z, 0 0 0 = onbekend ; plugin trees.hpp), zo doorgegeven
#          en onthouden (MAX_GONE). Een oudere plugin negeert het. "TREE 0 0 0 0 0" van de relay : lijst leegmaken.
#   TRNK : de stam van een omgehakte boom (HashId van de boom) is kapot ; onthouden zolang die boom in de lijst staat, en
#          dan na zijn TREE meegegeven.
#   FRSH : vlak voor STATE, zonder waarden : het spel heeft de wereld net geladen, dus daar staat alles er weer. Wat niemand
#          anders weg ziet (GONE_RADIUS), wordt vergeten ; de rest gaat in STATE mee en blijft voor allebei weg.
#   REGR : een boom of voorwerp uit de lijst (HashId) staat er weer omdat het spel het gebied opnieuw laadde. Antwoord : "REGR 0
#          HashId" aan iedereen (mag, vergeten) of de regel uit de lijst (TREE 0 of ODEL 0 ... 1 : blijft weg).
#   ODEL : objet de carte detruit chez un joueur (HashId hexadecimal ; plugin vanish.hpp, NOTES 6.28), retransmis tel
#          quel ; l'autre retire le meme objet. Ignore par un plugin plus ancien. Met een 1 erachter : blijft kapot,
#          onthouden (MAX_GONE). "ODEL 0 0" van de relay : lijst leegmaken.
#   SWST : interrupteur au sol (HashId hexadecimal, 1 enfonce / 0 relache ; plugin switches.hpp, NOTES 6.27),
#          retransmis tel quel ; l'autre enfonce son bouton tant que le joueur est dessus. Ignore par un plugin plus ancien.
#   ICE : pilier de glace de Cryonis (emplacement 0..2, numero, present 0/1, matrice 3x4 monde, cle de la scene),
#         retransmis dans la meme scene.
ICE_SLOTS = 3
#   FIRE : depart de feu chez un joueur (type de projectile 0..3, position monde, cle de la scene),
#          retransmis dans la meme scene.
FIRE_KINDS = 4
#   GRAS : gras of een kleine boom gemaaid (soort, vlaggen, plek, straal, kracht, scene) ; BRND : brandend gras, tegel van
#          8 x 8 cellen van 1,5 m met de cellen als bits (grass.hpp). Niet onthouden : gras groeit vanzelf terug.
GRASS_KINDS = {1, 2, 8}
MAX_GRASS_LINES = 100  # per soort, per speler per seconde ; de plugin stuurt er hoogstens 40
#   CAMP : zelfgelegd kampvuur (plek 0..7, nummer, 0 weg / 1 ligt er / 2 brandt, wereldplek, scene ; plugin campfire.hpp),
#          alleen in dezelfde scene doorgegeven. Een oudere plugin negeert het.
CAMP_SLOTS = 8
# HROT : phase de roue hydraulique (HashId, angle, vitesse angulaire, scene).
SCENE_EFFECTS = {"BOMB", "ICE", "ICEX", "FIRE", "GRAS", "BRND", "CAMP", "HROT", "VPRK", "HPRK"}
POSE_SCOPED = {"LIFE", "EMTX", "EDST", "EAS", "GDRP", "KAGO", "SWAI"}
SCENE_POSE_LIFETIME = 3.0
# TIME peut porter une 4e valeur : le minuteur de lune de sang du joueur, et une 5e : son climat
#   (le relais rend aux autres le climat du joueur de reference de la meteo, avec sa meteo).
# GIFT peut porter 2 valeurs de plus : le bonus de l'arme (bits WeaponModifier en hexadecimal, valeur).
# EAS peut porter une 3e valeur : le creneau de la sequence (protocole 5 ; absent = creneau 0).
# DROT peut porter une 3e valeur : les drapeaux d'etat de la Creature chez l'emetteur (bits, hexadecimal).
# GDRP peut porter 2 valeurs de plus : le bonus de l'arme (bits hexadecimaux, valeur) ; GPCK une 3e : 0 ramasse,
#   1 detruit (NOTES 5.96).
OPTIONAL_EXTRA = {"TIME": 2, "GIFT": 2, "EAS": 1, "DROT": 1, "GDRP": 2, "GPCK": 1, "TRCH": 1, "ODEL": 1, "GIVK": 5,
                  "TPQ": 1, "TPR": 1, "GIVE": 1, "GIVR": 1, "GIVD": 1, "PVP": 1, "SAVED": 1,
                  "WPN": 1}  # WPN : in welke hand (0 geen, 1 links, 2 rechts, 3 aan de riem)
# Bevestigde bezorging (plugin mail.hpp) : een gift, kledingstuk of sleutelvoorwerp raakt niet kwijt als er iemand wegvalt.
#   PROF <32 hex>        : nummer van de save (ook voor het logboek van coop_ledger.py) ; daaronder wordt de post bewaard.
#   CAP MAIL 1           : deze plugin kent het ; antwoord CAP MAIL 1, of 2 als er nog een speler bekend is, 0 = uit
#                          (dezelfde save speelt al via een nieuwere verbinding).
#   MAIL <id> <soort> <afzender of 0> <inhoud> : opnieuw bij elke verbinding, tot MACK <id> (het staat in een save).
#   GIVO <nr>            : de gever wil gift <nr> laten doorgaan. Is er een ja, dan legt de relay dat een keer vast, met GIVX
#                          voor de ontvanger en GIVT voor de gever als post ; anders GIVF <nr>. Hetzelfde nummer nog eens
#                          verandert niets.
#   ARMR en KITM gaan als post naar elke andere bekende save, ook als die speler er niet is.
MAX_MAILS = 256       # per save
MAIL_WINDOW = 64      # tegelijk onderweg ; minder dan de tabel van de plugin (mail.cpp)
MAX_MAIL_SAVES = 8
MAX_GIFTS = 256       # vastgelegde giften die we nog herkennen
MAX_OFFERS = 256      # open aanbiedingen van alle spelers samen ; een speler kan er 48 tegelijk hebben
MAIL_KINDS = ("GIVX", "GIVT", "ARMR", "KITM")
SAVE_ID = re.compile(r"[0-9a-f]{32}")
MAIL_ID = re.compile(r"[0-9a-f]{16}")
MAIL_TEXT = re.compile(r"[A-Za-z0-9_-]+( [A-Za-z0-9_-]+)*")
MAX_MAIL_TEXT = 300   # past met de kop erbij in een regel van de plugin (mail_table.hpp)
# Koroks die een speler al had voordat de partij opnieuw begon (<partij>.niet-delen.txt, met een regel "klaar <profiel>" per
# speler bij wie ze al op nul staan). Elke save zet ze zelf een keer op nul (plugin flags.cpp) ; daarna zijn het gewone Koroks.
#   CAP KRST 1                    : deze plugin kent het
#   KRST <kenmerk> <0|1> <hashes> : de lijst ; 1 = bij deze speler staan ze al op nul, dus alleen het kenmerk overnemen
#   KRSD <kenmerk>                : de spelstand van deze speler heeft het kenmerk ; pas nu gaan deze vlaggen van en naar hem
MAX_RESET_FLAGS = 32  # past in een regel van de plugin (korok_rules.hpp)

# Berichten voor een speler. Vanaf drie spelers (CAP TO 1) zet de plugin er het nummer van de ontvanger achter ; de relay
# geeft de regel dan alleen aan hem, zonder dat nummer. Zonder nummer (twee spelers, oudere plugin) : aan iedereen.
PERSONAL = ("TPQ", "TPR", "GIVE", "GIVR", "GIVD", "PVP", "SAVED")
# Hoeveel spelers tegelijk (--max-players). De mod kent een partner ; een derde krijgt FULL <aantal> en wordt afgesloten.
# Wie terugkomt (zelfde bijnaam, of zonder bijnaam zelfde adres) neemt altijd zijn eigen plek weer in, ook als zijn oude
# verbinding nog half openstaat ; na het wegvallen blijft die plek SEAT_KEEP seconden vrij voor die bijnaam of dat adres.
MAX_PLAYERS = 2
SEAT_KEEP = 30.0
SEAT_SILENT = 3.0     # s : zo lang stil, dan is de oude verbinding van iemand die terugkomt dood
SEAT_WAIT = 6.0       # s : zo lang wacht een nieuwe verbinding daar op

# Nature de chaque valeur, valeurs facultatives comprises : f nombre fini, i entier, x hexadecimal,
# n nom d'acteur, d entier decimal, s scene. Une ligne dont une valeur ne correspond pas est ignoree.
FIELD_KINDS = {"MTX": "f" * 12 + "ds", "POS": "fff", "TIME": "fiifi", "FLAG": "xi", "FLAGR": "xi", "FLAGL": "xi", "LIFE": "xi",
               "EMTX": "x" + "f" * 13, "HP": "ii", "GEAR": "xxx", "WPN": "ix" + "f" * 12 + "i", "SAVED": "i",
               "GIFT": "nixi", "MEAL": "i", "EAS": "xni", "DEMO": "nn", "TALK": "nn", "ACT": "i", "DROT": "xfx", "EDST": "xf",
               "GDRP": "xnfffixi", "GPCK": "xii", "BOMB": "iii" + "f" * 12 + "is", "FIRE": "ifffs", "GRAS": "iifffffs", "BRND": "iixxs", "CAMP": "iiifffs",
               "ICE": "iii" + "f" * 12 + "s", "ICEX": "iiis", "SWST": "xi", "ODEL": "xi", "TREE": "xfff", "TRNK": "x", "TRCH": "xi", "TROF": "x", "GYRO": "x" + "f" * 9, "SWAI": "xii", "KAGO": "i", "HROT": "xffs",
               "MPIN": "iifffi", "MSTP": "iifff", "PVP": "ii", "ARMR": "n", "KITM": "n", "QRWD": "xnddd", "TPQ": "i", "TPR": "i", "TPH": "iii",
               "GIVE": "iiniixi", "GIVK": "dddddd" + "n" * 5, "GIVR": "iii", "GIVD": "iii", "VEH": "x" + "f" * 12,
               "HORS": "xxxxx" + "f" * 12, "VPRK": "x" + "f" * 12 + "s", "EWNT": "xnii",
               "HPRK": "xxxxx" + "f" * 12 + "s"}

#   ESPN : vijand zonder kaartnummer (skelet in de nacht, Yiga ; plugin night_enemies.hpp) : kunstnummer (speler in
#          wiens wereld hij opdook x 2^24 + volgnummer), actornaam, staat (0 weg / 1 er / 2 verslagen), leven, matrix 3x4
#          in de wereld, scene. Alleen de eigenaar meldt 0 en 1. Niet bewaard : hij herhaalt het elke seconde. Een
#          oudere plugin negeert het.
STATE_FIELDS["ESPN"] = 17
FIELD_KINDS["ESPN"] = "xnii" + "f" * 12 + "s"
SCENE_EFFECTS.add("ESPN")
#   EARM : wapens van zo'n vijand (vier wapens en de pijl, None = niet opgegeven), vlak voor zijn ESPN ; alleen van de eigenaar.
STATE_FIELDS["EARM"] = 7
FIELD_KINDS["EARM"] = "xnnnnns"
SCENE_EFFECTS.add("EARM")
GEAR_WEAPON = re.compile(r"None|Weapon_(Sword|Lsword|Spear|Bow|Shield)_[0-9]{3}")
GEAR_ARROW = re.compile(r"None|(Normal|Fire|Ice|Electric|Ancient)Arrow|BombArrow_A")
#   RUNE : voorwerp dat een speler met Magnesis (soort 1) of Stasis (2) heeft, 3 = losgelaten en nog in beweging, 0 = klaar ;
#          HashId, klok van de zender in ms, wereldmatrix, scene (plugin rune_share.hpp). Een speler tegelijk : rune_allowed.
#   RIMP : klap op een voorwerp dat met Stasis stilstaat (HashId, stoot, raakpunt, 4 getallen van het spel, scene).
#          Een oudere plugin negeert beide.
STATE_FIELDS["RUNE"] = 16
FIELD_KINDS["RUNE"] = "ixi" + "f" * 12 + "s"
STATE_FIELDS["RIMP"] = 12
FIELD_KINDS["RIMP"] = "x" + "f" * 6 + "iiii" + "s"
SCENE_EFFECTS |= {"RUNE", "RIMP"}
#   ARRW : pijl van een speler in de vlucht (plugin arrows.hpp) : fase (0 uitgerust of op de boog, 1 vliegt, 2 ingeslagen, 3 weg), soort
#          (gewoon, vuur, ijs, stroom, bom, antiek), nummer (fase 0 : aantal per schot, 1..5), plek, snelheid in m/s, scene.
#          Grenzen in arrow_allowed. Een oudere plugin negeert het.
STATE_FIELDS["ARRW"] = 10
FIELD_KINDS["ARRW"] = "iii" + "f" * 6 + "s"
SCENE_EFFECTS.add("ARRW")
ARROW_KINDS = 6
ARROW_VOLLEY = 5
ARROW_SPEED = 400.0
ARROW_SILENT = 1.5    # s : zo lang niets gehoord, dan is de vlucht voorbij (plugin SilentMs)
MAX_ARROWS = 16       # per speler tegelijk in de lucht (plugin MaxFlights)
MAX_ARROW_LINES = 400 # per speler per seconde ; vijf pijlen tegelijk zijn er 100
RUNE_SILENT = 1.5  # s : zo lang niets gehoord, dan is het voorwerp weer vrij (plugin LostMs)
MAX_RUNES = 64
SPAWN_MAX_LIFE = 1000000
#   EHAS : kaartvijand die deze speler heeft en de ander misschien niet (plugin enemy_presence.hpp) : hash, actornaam, leven,
#          meeste leven, plek, scene. Is hij volgens LIFE al verslagen, dan krijgt de afzender dat te horen in plaats van
#          de ander : wat dood is voor de een, is dood voor allebei tot de bloedmaan. Een oudere plugin negeert het.
STATE_FIELDS["EHAS"] = 8
FIELD_KINDS["EHAS"] = "xniifffs"
SCENE_EFFECTS.add("EHAS")
RISING = ("_Bone", "Ganon", "SiteBoss", "_Boss")  # leven 0 is daar geen dood (plugin presence_rules.hpp, DeathCounts)
SPAWN_NUMBER = re.compile(r"[0-9a-f]{8}")

DECIMAL_INTEGER = re.compile(r"[+-]?[0-9]+")
SCENE_KEY = re.compile(r"MainField|[A-Za-z0-9_-]+/[A-Za-z0-9_-]+")
DIALOGUE_TOKEN = re.compile(r"[A-Za-z0-9_]{1,47}")


def valid_fields(kind, values):
    import math
    for spec, v in zip(FIELD_KINDS[kind], values):
        try:
            if spec == "f" and not math.isfinite(float(v)):
                return False
            if spec == "i":
                int(v)
            if spec == "x":
                if len(v) > 8:
                    return False
                int(v, 16)
            if spec == "n" and not (0 < len(v) <= 47 and all(ch.isascii() and (ch.isalnum() or ch == "_") for ch in v)):
                return False
            if spec == "d" and not DECIMAL_INTEGER.fullmatch(v):
                return False
            if spec == "s" and (len(v) > 63 or not SCENE_KEY.fullmatch(v)):
                return False
        except ValueError:
            return False
    return True


def aggro_kind(sequence):
    """Soort van een animatiereeks volgens AGGRO_RULES ; None : zegt niets."""
    return next((kind for kind, names in AGGRO_RULES if names.fullmatch(sequence)), None)


class Mood:
    """Wat een vijand van een speler weet, in het spel van die speler."""
    __slots__ = ("level", "at", "calm_at")

    def __init__(self, now):
        self.level, self.at, self.calm_at = None, now, None

    def note(self, sequence, now):
        kind = aggro_kind(sequence)
        if sequence == "None":  # zijn AI heeft nog niets gevraagd
            if self.level is None:
                self.level, self.at = CALM, now
        elif kind == "rustig":
            if (self.level or CALM) == CALM:
                self.level, self.at = CALM, now
            elif self.calm_at is None:
                self.calm_at = now
        elif kind is not None:
            old = self.read(now) or CALM
            self.level = max(old, SEEN if kind == "gezien" else FIGHT)
            self.at, self.calm_at = now, None

    def read(self, now, since=float("-inf")):
        if self.at < since:
            return None  # van voor een laadscherm
        if self.calm_at is not None and now - self.calm_at >= AGGRO_CALM:
            return CALM
        if self.level != CALM and now - self.at > AGGRO_KNOWN:
            return None
        return self.level


def aggro_choice(owner, dist, level, hit, crowd=None, boss=False, turn_done=False):
    """Wie wordt het doelwit van deze vijand, en waarom ? Alleen als hij nu mag wisselen (lease_decide).
    dist : speler -> meter ; level : speler -> CALM, SEEN, FIGHT of None (onbekend) ; hit : wie hem kort geleden raakte ;
    crowd : speler -> hoeveel andere vijanden vlakbij al met hem vechten ; turn_done : zijn aanval op owner is klaar."""
    crowd = crowd or {}
    seen = {pid: pid in hit or (level.get(pid) or CALM) >= SEEN for pid in dist}
    fight = owner in hit or level.get(owner) == FIGHT
    margin = max(LEASE_MARGIN, LEASE_MARGIN_FAR * dist[owner]) if not fight else (AGGRO_BOSS if boss else AGGRO_FIGHT)[1]
    for pid in sorted((p for p in dist if p != owner), key=lambda p: (p not in hit, dist[p], p)):
        if pid in hit and owner not in hit and dist[pid] <= AGGRO_TAKE:
            return pid, "klap"
        # Wie hem niet raakte, neemt hem niet af van wie dat wel deed ; wie niet gezien is, niet van wie gezien is.
        if pid not in hit and dist[owner] <= AGGRO_FAR and (owner in hit or (seen[owner] and level.get(pid) == CALM)):
            continue
        if level.get(owner) == CALM and not seen[owner] and seen[pid] and dist[pid] <= AGGRO_TAKE:
            return pid, "gezien"
        if fight and seen[owner] and seen[pid] and max(dist[owner], dist[pid]) <= AGGRO_SHARE:
            # Allebei in gevecht : om de beurt, na een klap of combo. Niet als hij dan een groep op een speler maakt.
            if turn_done and crowd.get(pid, 0) <= crowd.get(owner, 0) + 1:
                return pid, "om de beurt"
            continue
        if dist[pid] < dist[owner] - margin:
            return pid, "dichterbij"
    return owner, None


def valid_parked(matrix):
    """Wereldmatrix van iets dat stilstaat, met de grenzen van de plugin (SaneMtx) : draaiing tot 10, plek tot PARKED_POS."""
    return all(abs(float(v)) <= (PARKED_POS if i % 4 == 3 else 10.0) for i, v in enumerate(matrix))


def rune_allowed(owners, key, pid, kind, now):
    """Mag dit RUNE-bericht door ? owners : {(scene, HashId): (speler, soort, tijd)}. Wie als eerste vastpakt wint ; een
    voorwerp dat alleen nog uitrolt (soort 3) mag de ander overnemen, en Stasis (2) gaat voor Magnesis (1)."""
    for old in [k for k, (_, _, at) in owners.items() if now - at > RUNE_SILENT]:
        del owners[old]
    owner = owners.get(key)
    if owner is not None and owner[0] != pid and (kind not in (1, 2) or owner[1] != 3) and (kind, owner[1]) != (2, 1):
        return False
    if kind == 0:
        owners.pop(key, None)
        return True
    if owner is None and len(owners) >= MAX_RUNES:
        return False
    owners[key] = (pid, kind, now)
    return True


def arrow_allowed(state, phase, kind, number, spot, speed, now):
    """Mag dit ARRW-bericht door ? state : wat we van deze speler onthouden (vluchten : nummer -> (soort, laatst gehoord), en
    de teller van deze seconde). Een inslag of einde telt alleen voor een pijl die vloog, en maar een keer."""
    if (not 0 <= phase <= 3 or not 0 <= kind < ARROW_KINDS or not 1 <= number <= (ARROW_VOLLEY if phase == 0 else 65535)
            or any(abs(v) > PARKED_POS for v in spot) or any(abs(v) > ARROW_SPEED for v in speed)):
        return False
    second = int(now)
    if state.get("second") != second:
        state["second"], state["lines"] = second, 0
    state["lines"] += 1
    if state["lines"] > MAX_ARROW_LINES:
        return False
    if phase == 0:
        return True
    flights = state.setdefault("flights", {})
    for old in [n for n, (_, at) in flights.items() if now - at > ARROW_SILENT]:
        del flights[old]
    if phase == 1:
        if number not in flights and len(flights) >= MAX_ARROWS:
            return False
        flights[number] = (kind, now)
        return True
    return flights.pop(number, (None, 0))[0] == kind


def grass_allowed(counts, kind, now):
    """Mag dit GRAS- of BRND-bericht door ? counts : soort -> [seconde, aantal] van deze speler."""
    count = counts.setdefault(kind, [int(now), 0])
    if count[0] != int(now):
        count[:] = [int(now), 0]
    count[1] += 1
    return count[1] <= MAX_GRASS_LINES


def valid_pad(values):
    """PAD <id cible> <boutons hex> <stick x> <stick y> <duree ms> : valeurs bornees (outil de test)."""
    import math
    try:
        target, buttons, sx, sy, ms = int(values[0]), int(values[1], 16), float(values[2]), float(values[3]), int(values[4])
    except ValueError:
        return False
    return (0 <= target < 1000 and len(values[1]) <= 16 and buttons >= 0 and math.isfinite(sx) and math.isfinite(sy)
            and abs(sx) <= 100000 and abs(sy) <= 100000 and 0 <= ms <= 60000)


def valid_presence(values):
    """EHAS : zelfde grenzen als de plugin (presence_rules::ValidMessage)."""
    enemy, name, life, most = values[:4]
    return (SPAWN_NUMBER.fullmatch(enemy) is not None and int(enemy, 16) != 0 and name.startswith("Enemy_")
            and life.isdigit() and most.isdigit() and 0 < int(life) <= int(most) <= SPAWN_MAX_LIFE
            and all(abs(float(v)) < 20000.0 for v in values[4:7]))


def valid_spawn(pid, values):
    """ESPN van speler pid : zelfde grenzen als de plugin (night_rules::ValidMessage en SaneMtx). Welke namen echt een
    kopie krijgen beslist de plugin."""
    number, name, state, life = values[:4]
    if not SPAWN_NUMBER.fullmatch(number) or not name.startswith("Enemy_") or state not in ("0", "1", "2"):
        return False
    owner, serial = int(number[:2], 16), int(number[2:], 16)
    if owner == 0 or serial == 0 or (state != "2" and owner != pid):
        return False
    if not life.isdigit() or int(life) > SPAWN_MAX_LIFE:
        return False
    return all(abs(float(v)) <= (20000.0 if i % 4 == 3 else 10.0) for i, v in enumerate(values[4:16]))


def valid_gear(pid, values):
    """EARM van speler pid : zelfde grenzen als de plugin (night_rules::ValidWeapon en ValidArrow)."""
    number = values[0]
    return (SPAWN_NUMBER.fullmatch(number) is not None and int(number[:2], 16) == pid and int(number[2:], 16) != 0
            and all(GEAR_WEAPON.fullmatch(v) for v in values[1:5]) and GEAR_ARROW.fullmatch(values[5]) is not None)


class MoonWorld:
    """Bloedmaanstand van de wereld van een speler ; blijft bewaard als die even wegvalt."""

    def __init__(self):
        self.known = set()     # bloedmaanvlaggen die in deze wereld op 1 staan (zelf gemeld of doorgegeven)
        self.stale = {}        # vlag -> [wereld die hem wiste, tijdstip, zeker een bloedmaan] : een 1 van hier is oud
        self.moon = None       # laatst gemelde timer
        self.moon_at = float("-inf")  # tijdstip van de laatste bloedmaan hier
        self.moon_old = False  # een ander had al bloedmaan, deze wereld nog niet : timer telt niet mee


class Client:
    def __init__(self, sock, peer, pid):
        self.world = None   # MoonWorld, zie world_of
        self.sock, self.peer, self.pid = sock, peer, pid
        self.buf = b""
        self.count = 0
        self.times = 0
        self.last = None
        self.flags = 0
        self.dups = 0
        self.pending = collections.deque()  # (type, hachage) a relire par petits paquets
        self.next_state_at = 0.0
        self.state_scene_since = 0.0
        self.pilot = False  # outil de test (tools/pilot.py), pas un joueur
        self.moon = None    # dernier minuteur de lune de sang annonce
        self.weather = None  # derniere meteo annoncee
        self.climate = None  # dernier climat annonce (TIME, 5e valeur)
        self.version = None  # version du protocole annoncee par VER
        self.mod = None  # modversie die de launcher van de gast noemt (MOD), alleen om te tonen
        self.challenge = secrets.token_hex(8)  # defi de HELLO, neuf a chaque connexion
        self.authed = False  # reponse au defi acceptee (AUTH)
        self.outbox = collections.deque()  # (heure d'envoi, octets restants, portee de carte), dans l'ordre
        self.output_bytes = 0
        self.connected_at = time.monotonic()
        self.closing = None  # motif de fermeture apres l'envoi de REFUSE ou DENY
        self.pos = None      # derniere position MTX, dans sa carte, pour l'arbitre (NOTES 6.11)
        self.scene = None
        self.scene_at = 0.0
        self.grass = {}  # grass_allowed
        self.scene_since = 0.0
        self.halted = False   # EHLT 1
        self.wants = False    # CAP WANT 1 of een EWNT : deze plugin meldt wat gevolgde vijanden willen
        self.dead = False     # HP 0
        self.stopped = False  # laatst geziene uitkomst van lease_stopped
        self.close_deadline = None
        self.nickname = None
        self.waiting = False   # server vol : nog niet beslist of deze verbinding erin mag (seat_check)
        self.gone = set()      # HashId's die in zijn geladen open wereld weg zijn
        self.fresh = False     # FRSH : zijn spel heeft de wereld net geladen, alles staat er weer
        self.seated = False    # heeft een plek (MAX_PLAYERS)
        self.held = []         # regels die tijdens het wachten binnenkwamen
        self.heard_at = self.connected_at
        self.beast_cap = False
        self.beast_mixed = False
        self.save_id = None    # PROF
        self.reset_cap = False # CAP KRST 1
        self.reset_told = None # save waarvoor KRST al verstuurd is
        self.reset_ok = False  # KRSD : de tegengehouden Koroks staan bij hem op nul en tellen nu gewoon mee
        self.mail_cap = False  # CAP MAIL 1
        self.mail_key = None   # save_id zolang deze verbinding de post krijgt
        self.mail_level = 0    # laatst gemelde CAP MAIL
        self.mailed = set()    # al verstuurd over deze verbinding, nog niet bevestigd
        self.give_cook = None  # (volgnummer, gerecht) van de laatste GIVK


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=47800)
    parser.add_argument("--log", default=None)
    parser.add_argument("--state", default=None, help="fichier JSON ou garder la memoire du serveur")
    parser.add_argument("--shutdown-stdin", action="store_true", help="accepter SHUTDOWN sur l'entree standard")
    parser.add_argument("--lag", type=float, default=0.0, help="essai : retard de chaque ligne envoyee (ms)")
    parser.add_argument("--jitter", type=float, default=0.0, help="essai : retard supplementaire au hasard (ms)")
    if RutaTelemetry is not None:
        parser.add_argument("--ruta-telemetry", action="store_true", help="essai local : observations Ruta sur abonnement")
    parser.add_argument("--ledger", default=None,
                        help="fichier SQLite du journal des transferts d'objets (docs/TRANSACTIONS_OBJETS.md)")
    parser.add_argument("--pretend-version", type=int, default=None,
                        help="essai : se presenter avec une autre version du protocole (refus du jeu)")
    parser.add_argument("--password", default=None,
                        help="mot de passe de la session (sinon variable d'environnement COOP_PASSWORD ; vide = aucun)")
    parser.add_argument("--friendly-fire", type=int, choices=(0, 1), default=0,
                        help="elkaar raken : 0 uit (standaard), 1 aan ; geldt voor alle spelers")
    parser.add_argument("--max-players", type=int, default=MAX_PLAYERS, help="spelers tegelijk (tools/pilot.py telt niet mee)")
    parser.add_argument("--handshake-timeout", type=float, default=HANDSHAKE_TIMEOUT,
                        help="delai maximal d'entree dans la session (secondes)")
    args = parser.parse_args()
    ruta_enabled = getattr(args, "ruta_telemetry", False)
    if ruta_enabled and args.host != "127.0.0.1":
        parser.error("--ruta-telemetry requiert l'ecoute sur 127.0.0.1")
    if not 0 < args.handshake_timeout < float("inf"):
        parser.error("--handshake-timeout doit etre positif et fini")
    mod_version = read_mod_version()
    proto = args.pretend_version if args.pretend_version is not None else PROTOCOL_VERSION
    password = args.password if args.password is not None else os.environ.get("COOP_PASSWORD")
    if not password:
        password = None

    stop_requested = threading.Event()

    def request_shutdown(*_):
        stop_requested.set()

    def read_shutdown():
        for line in sys.stdin:
            if line.rstrip("\r\n") == "SHUTDOWN":
                request_shutdown()
                return
        request_shutdown()  # launcher weg (buis dicht) : anders blijft deze server de poort bezet houden

    signal.signal(signal.SIGINT, request_shutdown)
    if args.shutdown_stdin or os.environ.get("BOTW_COOP_SHUTDOWN_STDIN") == "1":
        # Le tube du lanceur n'est pas une socket selectionnable sous Windows.
        threading.Thread(target=read_shutdown, daemon=True).start()

    fh = open(args.log, "a", encoding="utf-8") if args.log else None

    def log(text):
        line = f"{datetime.datetime.now().strftime('%H:%M:%S.%f')[:-3]} {text}"
        try:
            print(line, flush=True)
        except (OSError, ValueError):
            pass   # launcher weg (buis dicht) : het spel van de ander loopt door
        try:
            if fh:
                fh.write(line + "\n")
                fh.flush()
        except (OSError, ValueError):
            pass   # schijf vol

    sel = selectors.DefaultSelector()
    # --host peut lister plusieurs adresses separees par des virgules (reseau local + adresse d'un VPN
    # comme Tailscale ou ZeroTier, choisie par l'utilisateur dans le launcher) : une ecoute par adresse.
    for host in [h.strip() for h in args.host.split(",") if h.strip()]:
        srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        if hasattr(socket, "SO_EXCLUSIVEADDRUSE"):
            # Windows : SO_REUSEADDR y laisse un second relais ecouter le meme port sans erreur, et les
            # jeux se repartissent entre les deux (constate le 2026-11-13, essai gr3). Port exclusif.
            srv.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        else:
            srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        srv.bind((host, args.port))
        srv.listen(8)
        srv.setblocking(False)
        sel.register(srv, selectors.EVENT_READ, None)
    log(f"relais en ecoute sur {args.host}:{args.port}, protocole v{proto}, "
        f"{'mot de passe de session demande' if password else 'sans mot de passe'}")
    log(f"elkaar raken : {'aan' if args.friendly_fire else 'uit'}")
    if args.lag > 0 or args.jitter > 0:
        log(f"essai de latence : {args.lag:.0f} ms + jusqu'a {args.jitter:.0f} ms au hasard sur chaque ligne envoyee")
    refusals = {}  # adresse -> nombre de refus de version (journal limite)

    clients = {}
    next_pilot_id = 1000
    ledger = None
    if args.ledger:
        if coop_ledger is None:
            parser.error("--ledger requiert tools/coop_ledger.py a cote du relais")
        journal = coop_ledger.Ledger(args.ledger, timeout=1.0)  # een wachtende database zet iedereen stil
        ledger = coop_ledger.LedgerProtocol(
            journal, lambda c, text: send(c, text),
            lambda c: [o for o in clients.values() if o is not c and not o.pilot and entered(o)], log)
        log(f"journal des transferts : {args.ledger} (partie {journal.session_id}, "
            f"{len(journal.escrow())} objet(s) en depot, {len(journal.disputes())} divergence(s))")

    def free_player_id():
        # Plus petit identifiant libre : un joueur qui revient retrouve en general le sien,
        # et les outils de test (identifiants >= 1000) ne decalent pas les joueurs.
        used = {c.pid for c in clients.values()}
        pid = 1
        while pid in used:
            pid += 1
        return pid

    # Memoire du serveur : drapeaux partages deja a 1 (hachages), dernier etat du monde.
    flags = set()
    # Drapeaux « lune de sang » actuellement a 1 : contrairement aux autres, ils
    # sortent de la memoire quand un joueur signale leur remise a zero.
    moon_flags = set()
    lives = {}           # (carte, identifiant d'ennemi) -> derniere vie annoncee
    felled = {}          # HashId van een boom -> bericht, oudste eerst
    no_trunk = set()     # HashId's uit felled waarvan ook de stam kapot is
    regrown_at = None    # speltijd van de laatste bloedmaan die de lijsten wiste
    broken = {}          # HashId van een kapot voorwerp -> scene, oudste eerst
    picked = {}          # vlag van een voorwerp dat vanzelf terugkomt -> (vervaltijd, bericht), oudste eerst
    gone_at = {}         # HashId uit felled of broken -> plek (x, z) van wie het meldde ; na een herstart onbekend
    gone_left = []       # (tot wanneer, gone, laatste plek, bijnaam) van wie net wegviel : zijn spel loopt misschien door
    fires = {}           # HashId van een vuur -> (vervaltijd, bericht), oudste eerst
    last_time = None
    session_abs = None   # heure de la session en unites absolues (jours * 360 + heure)
    clock_owner = None
    owner_changes = 0
    rupees = None        # gedeelde portemonnee (None : nog niemand binnen)
    rupee_totals = collections.OrderedDict()  # eerdere totalen, nieuwste achteraan
    rescues = {}         # redder (rescue_key) -> time.time() waarop die weer kan redden
    dirty = False
    limits_logged = set()

    def full(memory, limit, name):
        if len(memory) < limit:
            return False
        if name not in limits_logged:
            limits_logged.add(name)
            log(f"borne de memoire atteinte : {name} ({limit})")
        return True

    def remember(memory, limit, h, message, lifetime):
        memory.pop(h, None)
        while len(memory) >= limit:
            del memory[next(iter(memory))]
        memory[h] = (time.monotonic() + lifetime, message)

    def remember_gone(memory, h, value):
        nonlocal dirty
        if memory.get(h) == value:
            return
        memory.pop(h, None)
        while len(memory) >= MAX_GONE:
            gone_at.pop(oldest := next(iter(memory)), None)
            del memory[oldest]
        memory[h] = value
        dirty = True

    def gone_lines():
        """Voor client.pending : de stam na zijn boom."""
        return [("TREE", h) for h in felled] + [("TRNK", h) for h in felled if h in no_trunk] + [("ODEL", h) for h in broken]

    def note_gone(client, h):
        """Weg in de open wereld : ook bij wie het bericht nu krijgt."""
        if client.scene != OPEN_WORLD or client.pos is None:
            return
        gone_at[h] = (client.pos[0], client.pos[2])
        for c in clients.values():
            if entered(c) and not c.pilot and c.scene == OPEN_WORLD:
                c.gone.add(h)

    def gone_for_other(client, h):
        """Ziet een ander dit nog weg zijn ? Wie ver weg is telt niet : zijn spel zet het bij terugkomst zelf ook terug."""
        def near(pos):
            return pos is None or h not in gone_at or math.dist((pos[0], pos[2]), gone_at[h]) <= GONE_RADIUS
        now = time.monotonic()
        gone_left[:] = [entry for entry in gone_left if now < entry[0]]
        return any(c is not client and h in c.gone and c.scene == OPEN_WORLD and near(c.pos) for c in clients.values()) \
            or any(h in gone and near(pos) for _, gone, pos, _ in gone_left)

    def bring_back(hashes):
        nonlocal dirty
        for h in hashes:
            felled.pop(h, None)
            broken.pop(h, None)
            gone_at.pop(h, None)
            dirty = True
            for c in list(clients.values()):
                c.gone.discard(h)
                if entered(c):
                    send(c, f"REGR 0 {h:08x}\n")

    def world_loaded(client):
        """FRSH voor STATE : het spel zette bij hem alles terug. Wat niemand anders meer weg ziet, komt voor allebei terug."""
        if not client.fresh:
            return
        client.fresh = False
        client.gone.clear()
        old = [h for h in (*felled, *(h for h, scene in broken.items() if scene == OPEN_WORLD)) if not gone_for_other(client, h)]
        if old:
            log(f"{len(old)} bomen en voorwerpen staan er weer : speler {client.pid} laadde en niemand anders zag ze weg")
        bring_back(old)

    # Beloningen per queststap : vlag -> (bijnaam of nummer van de gever, {actornaam : inhoud van QRWD}).
    quest_rewards = {}

    def add_quest_reward(giver, payload):
        """Nieuw ? Onthouden en True. Al bekend, van een ander, of vol : False."""
        nonlocal dirty
        parts = payload.split()
        h = int(parts[0], 16)
        if h == 0 or h in blocked_flags or parts[2] not in QUEST_REWARD_KINDS or not 1 <= int(parts[4]) <= 999 or int(parts[3]) < 0 \
                or parts[1].startswith("Armor_"):
            return False
        if h not in quest_rewards and len(quest_rewards) >= MAX_QUEST_REWARDS:
            return False
        owner, items = quest_rewards.setdefault(h, (giver, {}))
        if owner != giver or parts[1] in items or len(items) >= MAX_REWARDS_PER_STEP:
            return False
        items[parts[1]] = payload
        dirty = True
        return True

    mailbox = {}      # save -> [[id, soort, save van de afzender of "", inhoud]] ; elke bekende save heeft een (lege) lijst
    gift_offers = {}  # (save van de gever, volgnummer) -> {item, giver, to : None of (save of None, verbinding)}
    gifts_done = {}   # "save:volgnummer" -> None, op volgorde
    gifts_told = []   # vastgelegd in deze ronde, nog te vertellen : (saves, verbinding zonder post of None, regel)
    gifts_unsaved = False

    def gifts_save():
        nonlocal gifts_unsaved
        if gifts_unsaved:
            gifts_unsaved = False
            save_state()

    def gifts_tell():
        """Na alle regels van een speler : een keer vastleggen, dan pas vertellen. Een ja op 48 cadeaus tegelijk gaf 48 keer
        opslaan achter elkaar, en zolang stond de hele server stil."""
        gifts_save()
        told = gifts_told[:]
        gifts_told.clear()
        for keys, receiver, line in told:
            if receiver is not None and receiver.sock in clients:
                send(receiver, line)
            for c in list(clients.values()):
                if c.mail_key is not None and c.mail_key in keys:
                    mail_deliver(c)

    def mail_deliver(client):
        gifts_save()   # nooit een gift vertellen die nog niet vastligt
        for mail_id, kind, sender, text in mailbox.get(client.mail_key, [])[:MAIL_WINDOW]:
            if mail_id not in client.mailed:
                client.mailed.add(mail_id)
                pid = next((c.pid for c in clients.values() if sender and c.mail_key == sender), 0)
                send(client, f"MAIL {mail_id} {kind} {pid} {text}\n")

    def mail_post(key, kind, sender, text):
        nonlocal dirty
        box = mailbox.setdefault(key, [])
        if len(box) >= MAX_MAILS:
            return False
        box.append([secrets.token_hex(8), kind, sender or "", text])
        dirty = True
        return True

    def mail_open(client):
        nonlocal dirty
        if client.pilot or not client.mail_cap or client.save_id is None or client.mail_key == client.save_id:
            return
        for other in list(clients.values()):
            if other.mail_key == client.save_id:
                other.mail_key = None
                other.mail_level = 0
                send(other, "CAP MAIL 0\n")
        if client.save_id not in mailbox and len(mailbox) >= MAX_MAIL_SAVES:
            here = {c.mail_key for c in clients.values()}
            away = [key for key in mailbox if key not in here]
            if not away:
                return
            # Liefst een save zonder post, anders de save die het langst weg is.
            gone = next((key for key in away if not mailbox[key]), away[0])
            log(f"post : een oude save vergeten ({len(mailbox[gone])} berichten)")
            del mailbox[gone]
        client.mail_key = client.save_id
        client.mailed.clear()
        mailbox[client.mail_key] = mailbox.pop(client.mail_key, [])   # laatst gezien achteraan
        dirty = True
        for c in list(clients.values()):
            level = 2 if len(mailbox) > 1 else 1
            if c.mail_key is not None and c.mail_level != level:
                c.mail_level = level
                send(c, f"CAP MAIL {level}\n")
        log(f"joueur {client.pid} : post aan, {len(mailbox[client.mail_key])} berichten te bezorgen")
        mail_deliver(client)

    def mail_save_id(client, parts):
        # Alleen meelezen : het logboek (coop_ledger.py) behandelt PROF zelf. Zonder logboek is de regel hier klaar.
        if len(parts) != 2 or parts[0] != "PROF" or client.pilot or not SAVE_ID.fullmatch(parts[1]):
            return False
        if client.save_id != parts[1]:
            client.reset_ok = False
        client.save_id = parts[1]
        mail_open(client)
        reset_tell(client)
        return ledger is None

    def reset_tell(client):
        if not reset_tag or client.pilot or not client.reset_cap or client.save_id in (None, client.reset_told):
            return
        client.reset_told = client.save_id
        ready = any(client.save_id.startswith(name) for name in reset_done)
        send(client, f"KRST {reset_tag} {int(ready)} {' '.join(f'{h:08x}' for h in sorted(blocked_flags))}\n")

    def withheld(client, h):
        return h in blocked_flags and not client.reset_ok

    def mail_ack(client, mail_id):
        nonlocal dirty, gifts_unsaved
        box = mailbox.get(client.mail_key, [])
        entry = next((e for e in box if e[0] == mail_id), None)
        if entry is None:
            return
        box.remove(entry)
        client.mailed.discard(mail_id)
        dirty = True
        log(f"joueur {client.pid} : post {mail_id} ({entry[1]}) staat in de save")
        if entry[1].startswith("GIV"):
            gifts_unsaved = True
            gifts_told.append(((client.mail_key,), None, ""))
        else:
            mail_deliver(client)

    def share_item(client, kind, name):
        """ARMR of KITM als post naar elke andere save."""
        for key in list(mailbox):
            if key != client.save_id and not any(e[1] == kind and e[3] == name for e in mailbox[key]):
                if not mail_post(key, kind, client.mail_key, name):
                    log(f"post : {kind} {name} past niet meer bij een speler die lang weg is")
        for c in list(clients.values()):
            if c is not client and c.mail_key is not None:
                mail_deliver(c)

    def gift_offer(client, serial, item):
        key = (client.mail_key, serial)
        cook = f" {client.give_cook[1]}" if client.give_cook is not None and client.give_cook[0] == serial else ""
        gift_offers.pop(key, None)
        gifts_done.pop(f"{key[0]}:{serial}", None)
        gift_offers[key] = {"item": item + cook, "giver": client, "to": None}
        while len(gift_offers) > MAX_OFFERS:
            del gift_offers[next(iter(gift_offers))]

    def gift_answer(client, giver_pid, serial, yes):
        giver = next((c for c in clients.values() if c.pid == giver_pid and c.mail_key is not None), None)
        offer = gift_offers.get((giver.mail_key, serial)) if giver is not None else None
        if offer is None or giver is client:
            return
        if not yes:
            if offer["to"] is None or offer["to"][1] is client:
                del gift_offers[(giver.mail_key, serial)]
        elif offer["to"] is None:
            offer["to"] = (client.mail_key, client)

    def gift_decide(client, serial):
        nonlocal dirty, gifts_unsaved
        key = client.mail_key
        done = f"{key}:{serial}"
        if key is not None and done in gifts_done:
            return   # al vastgelegd ; GIVT is onderweg of al bevestigd
        offer = gift_offers.get((key, serial)) if key is not None else None
        to, receiver = offer["to"] if offer is not None and offer["to"] is not None else (None, None)
        text = f"{serial} {offer['item']}" if offer is not None else ""
        # Een ontvanger zonder post moet er nog zijn, en ons nog onder hetzelfde nummer kennen.
        possible = receiver is not None and len(text) <= MAX_MAIL_TEXT and (
            to != key and len(mailbox.get(to, ())) < MAX_MAILS if to is not None
            else receiver.sock in clients and offer["giver"] is client)
        if not possible or len(mailbox.get(key, ())) >= MAX_MAILS:
            log(f"joueur {client.pid} : gift {serial} gaat niet door, het voorwerp blijft bij de gever")
            send(client, f"GIVF {serial}\n")
            return
        if to is not None:
            mail_post(to, "GIVX", key, text)
        mail_post(key, "GIVT", to, text)
        del gift_offers[(key, serial)]
        gifts_done[done] = None
        while len(gifts_done) > MAX_GIFTS:
            del gifts_done[next(iter(gifts_done))]
        dirty = gifts_unsaved = True
        log(f"joueur {client.pid} : gift {serial} vastgelegd ({offer['item'].split()[1]})")
        gifts_told.append(((key, to), receiver if to is None else None, f"GIVD {client.pid} {serial} {receiver.pid} 1\n"))

    def forget_world_events(why):
        nonlocal dirty
        if felled or fires or broken:
            log(f"{len(felled)} omgehakte bomen, {len(broken)} kapotte voorwerpen en {len(fires)} vuren vergeten : {why}")
            dirty = True
        felled.clear()
        no_trunk.clear()
        fires.clear()
        broken.clear()
        gone_at.clear()
        gone_left.clear()
        for c in clients.values():
            c.gone.clear()
        picked.clear()
        # Ook wie zelf nog geen bloedmaan had : anders haalt zijn spel bomen weg die bij de ander weer staan.
        for c in list(clients.values()):
            if entered(c):
                send(c, GONE_CLEAR)

    def enter_room(client, now):
        """Alleen in een schrijn of Goddelijk Beest : het spel heeft de zaal net opnieuw geladen, dus alles staat er weer."""
        room = client.scene
        if room is None or room == OPEN_WORLD or any(c is not client and in_scene(c, room, now) for c in clients.values()):
            return
        old = [h for h, scene in broken.items() if scene == room]
        for h in old:
            del broken[h]
        if old:
            log(f"{len(old)} kapotte voorwerpen in {room} vergeten : speler {client.pid} komt er alleen binnen")

    # Vlaggen die in deze partij nooit worden doorgegeven of bewaard : een speler begint daarmee opnieuw,
    # terwijl de ander ze al heeft (<partij>.niet-delen.txt, een hash van 8 tekens per regel). Met een regel "klaar <profiel>"
    # (het hele nummer of minstens de eerste 8 tekens) erbij zet elke andere save ze een keer op nul en gelden ze daarna weer.
    blocked_flags = set()
    reset_done = set()
    reset_tag = None
    if args.state:
        try:
            with open(os.path.splitext(args.state)[0] + ".niet-delen.txt", encoding="utf-8") as f:
                for line in f:
                    word = line.split("#", 1)[0].strip()
                    ready = re.fullmatch(r"klaar\s+([0-9a-f]{8,32})", word.lower())
                    if ready:
                        reset_done.add(ready[1])
                    elif len(word) == 8:
                        try:
                            blocked_flags.add(int(word, 16))
                        except ValueError:
                            pass
        except (OSError, UnicodeDecodeError):
            pass
        if blocked_flags:
            log(f"{len(blocked_flags)} vlaggen worden in deze partij niet gedeeld")
        if reset_done and len(blocked_flags) > MAX_RESET_FLAGS:
            log(f"te veel vlaggen om opnieuw te beginnen (hooguit {MAX_RESET_FLAGS}) : ze blijven tegengehouden")
        elif reset_done and blocked_flags:
            reset_tag = f"{zlib.crc32(' '.join(f'{h:08x}' for h in sorted(blocked_flags)).encode()) or 1:08x}"
            log(f"opnieuw beginnen met {len(blocked_flags)} Koroks (kenmerk {reset_tag}), al klaar : {len(reset_done)} spelers")

    if args.state and os.path.exists(args.state):
        with open(args.state, encoding="utf-8") as f:
            data = json.load(f)
        # Alleen wat na het opnieuw beginnen gevonden is telt ; een oudere lijst uit dit bestand niet.
        saved_reset = data.get("reset_flags")
        found_again = {str(h) for h in saved_reset} if reset_tag and isinstance(saved_reset, list) else set()
        for name, memory, limit in (("flags", flags, MAX_FLAGS), ("moon_flags", moon_flags, MAX_MOON_FLAGS)):
            for h in data.get(name, []):
                if full(memory, limit, name):
                    break
                if int(h, 16) in blocked_flags and h not in found_again:
                    continue
                if int(h, 16) in SESSION_FLAGS:
                    continue   # garde par un relais plus ancien : ne plus le rejouer (NOTES 6.90)
                memory.add(int(h, 16))
            full(memory, limit, name)
        if wrong := {h for h in flags if misplaced_flag(h, flags)}:
            flags -= wrong
            log(f"{len(wrong)} vlaggen van torens en Beesten horen niet bij deze partij, weggelaten")
        # Een kapot of zelfgemaakt bestand mag de server niet laten vallen : alleen geldige regels.
        saved_gone = {name: data[name] if isinstance(data.get(name), list) else [] for name in ("felled", "broken", "no_trunk")}
        for line in saved_gone["felled"]:
            parts = str(line).split()
            if len(parts) == 4 and valid_fields("TREE", parts) and int(parts[0], 16) > 0 and len(felled) < MAX_GONE:
                felled[int(parts[0], 16)] = " ".join(parts)
        for h in saved_gone["no_trunk"]:
            if valid_fields("TRNK", [str(h)]) and int(str(h), 16) in felled:
                no_trunk.add(int(str(h), 16))
        for h in saved_gone["broken"]:
            if valid_fields("ODEL", [str(h)]) and int(str(h), 16) > 0 and len(broken) < MAX_GONE:
                broken[int(str(h), 16)] = OPEN_WORLD
        saved_rewards = data.get("quest_rewards")
        for entry in saved_rewards if isinstance(saved_rewards, list) else []:
            if isinstance(entry, list) and len(entry) == 2 and all(isinstance(x, str) for x in entry) \
                    and len(entry[1].split()) == 5 and valid_fields("QRWD", entry[1].split()):
                add_quest_reward(entry[0], entry[1])
        saved_mail = data.get("mail")
        for key, entries in saved_mail.items() if isinstance(saved_mail, dict) else ():
            if SAVE_ID.fullmatch(key) and isinstance(entries, list) and len(mailbox) < MAX_MAIL_SAVES:
                mailbox[key] = [e for e in entries if isinstance(e, list) and len(e) == 4 and all(isinstance(x, str) for x in e)
                                and MAIL_ID.fullmatch(e[0]) and e[1] in MAIL_KINDS and (e[2] == "" or SAVE_ID.fullmatch(e[2]))
                                and len(e[3]) <= MAX_MAIL_TEXT and MAIL_TEXT.fullmatch(e[3])][:MAX_MAILS]
        saved_gifts = data.get("gifts_done")
        for done in saved_gifts[-MAX_GIFTS:] if isinstance(saved_gifts, list) else ():
            if isinstance(done, str) and re.fullmatch(r"[0-9a-f]{32}:[0-9]{1,10}", done):
                gifts_done[done] = None
        dirty = False
        last_time = data.get("time")
        if last_time:
            try:
                h, d = last_time.split()[:2]
                session_abs = float(d) * 360.0 + float(h)
            except ValueError:
                last_time = None
        saved_rupees = data.get("rupees")
        if isinstance(saved_rupees, int) and not isinstance(saved_rupees, bool) and 0 <= saved_rupees <= MAX_RUPEES:
            rupees = saved_rupees
            old_totals = data.get("rupee_totals")
            for total in [*(old_totals if isinstance(old_totals, list) else ())][-MAX_RUPEE_TOTALS:] + [rupees]:
                if isinstance(total, int) and not isinstance(total, bool) and 0 <= total <= MAX_RUPEES:
                    rupee_totals[total] = None
        saved_rescues = data.get("rescues")
        for key, until in (saved_rescues.items() if isinstance(saved_rescues, dict) else ()):
            if isinstance(until, (int, float)) and 0 < until - time.time() <= RESCUE_DELAY:
                rescues[key] = float(until)
        log(f"memoire relue : {len(flags)} drapeaux, {len(moon_flags)} de lune de sang ({args.state})")
        if rupees is not None:
            log(f"gedeelde rupees teruggelezen : {rupees}")

    save_failures = 0
    save_retry_at = None

    def save_state():
        nonlocal dirty, save_failures, save_retry_at
        save_retry_at = None
        if not args.state or not dirty:
            return
        tmp = args.state + ".tmp"
        try:
            with open(tmp, "w", encoding="utf-8") as f:
                # dumps en niet dump : dat laatste schrijft stukje voor stukje, zes keer zo traag, en zolang wacht iedereen.
                f.write(json.dumps({"flags": sorted(f"{h:08x}" for h in flags),
                           "reset_flags": sorted(f"{h:08x}" for h in flags & blocked_flags),
                           "moon_flags": sorted(f"{h:08x}" for h in moon_flags), "time": last_time,
                           "rupees": rupees, "rupee_totals": list(rupee_totals), "felled": list(felled.values()),
                           "no_trunk": [f"{h:08x}" for h in felled if h in no_trunk],
                           "broken": [f"{h:08x}" for h, scene in broken.items() if scene == OPEN_WORLD],
                           "quest_rewards": [[giver, line] for giver, items in quest_rewards.values() for line in items.values()],
                           "mail": mailbox, "gifts_done": list(gifts_done),
                           "rescues": {k: v for k, v in rescues.items() if v > time.time()}}))
            os.replace(tmp, args.state)
        except OSError as exc:
            # Bestand even bezet (virusscanner, back-up) of schijf vol : de sessie loopt door, zo meteen opnieuw. Een los
            # geval is normaal (6 keer in de sessie van 22-12-2026) ; pas melden als het niet vanzelf overgaat.
            save_failures += 1
            save_retry_at = time.monotonic() + SAVE_RETRY
            if save_failures == SAVE_FAILURES_LOGGED:
                log(f"geheugen niet opgeslagen ({type(exc).__name__}), nieuwe pogingen volgen")
            return
        if save_failures >= SAVE_FAILURES_LOGGED:
            log(f"geheugen weer opgeslagen na {save_failures} pogingen")
        save_failures = 0
        dirty = False

    def entered(client):
        return (client.pilot or client.version is not None) and (not password or client.authed) and not client.waiting

    def rescue_key(client):
        # De bijnaam blijft gelijk na opnieuw verbinden, het nummer niet altijd. Zonder (unieke) bijnaam : het nummer.
        # Alleen een afdruk : de bijnaam zelf hoort niet in het geheugenbestand.
        twins = [c for c in clients.values() if c.nickname and c.nickname == client.nickname]
        if len(twins) != 1:
            return f"J{client.pid}"
        return hashlib.sha256(client.nickname.encode("ascii")).hexdigest()[:16]

    def rescue_left(client):
        # Een verzette pc-klok maakt de wachttijd nooit langer dan RESCUE_DELAY.
        return min(RESCUE_DELAY, max(0.0, rescues.get(rescue_key(client), 0.0) - time.time()))

    def tell_rescue(target, about):
        send(target, f"RCLK {about.pid} {math.ceil(rescue_left(about))}\n")

    left = []            # (bijnaam, adres, tot wanneer) van wie net wegviel : zijn plek blijft even vrij
    fulls = {}           # adres -> aantal weigeringen omdat de server vol is (logboek begrensd)

    def same_player(client, nickname, address):
        # Op het adres alleen als geen van beiden een bijnaam heeft : achter een adres kunnen meer mensen zitten.
        if client.nickname or nickname:
            return client.nickname == nickname
        return client.peer[0] == address

    def seat_check(client, now):
        """Server vol of niet ; beslist of client erin mag, moet wachten of wordt geweigerd."""
        left[:] = [seat for seat in left if seat[2] > now]
        others = [c for c in clients.values() if c.seated and c is not client]
        mine = [seat for seat in left if same_player(client, seat[0], seat[1]) or seat[1] == client.peer[0]]
        kept = [seat for seat in left if seat not in mine]
        if len(others) + len(kept) >= args.max_players:
            old = min((c for c in others if same_player(client, c.nickname, c.peer[0])), key=lambda c: c.heard_at, default=None)
            if not client.waiting:
                # Eerst zijn bijnaam afwachten : die komt pas na WELCOME.
                client.waiting = True
                client.waiting_since = now
                return
            if old is not None and now - old.heard_at < SEAT_SILENT and now - client.waiting_since < SEAT_WAIT:
                return
            if old is None or now - old.heard_at < SEAT_SILENT:
                fulls[client.peer[0]] = n = fulls.get(client.peer[0], 0) + 1
                if n <= 3 or n % 100 == 0:
                    log(f"joueur {client.pid} geweigerd : server vol ({args.max_players} spelers, weigering n.{n})")
                close_after(client, f"FULL {args.max_players}\n", "server vol")
                return
            log(f"joueur {client.pid} neemt de plek van speler {old.pid} weer in (oude verbinding {now - old.heard_at:.0f} s stil)")
            drop(old, "vervangen door zijn nieuwe verbinding")
        left[:] = kept
        client.seated = True
        if client.waiting:
            client.waiting = False
            # Wat hij intussen stuurde, alsnog gewoon behandelen.
            client.buf = b"".join(raw + b"\n" for raw in client.held) + client.buf
            client.held = []
        if len(others) >= 2:
            for c in clients.values():
                send(c, "CAP TO 1\n")
        if client.authed:
            greet(client)

    def greet(client):
        send(client, f"RULE FF {args.friendly_fire}\n")
        for other in list(clients.values()):
            if other is not client and other.nickname and entered(other):
                send(client, f"NICK {other.pid} {other.nickname}\n")
        for other in list(clients.values()):
            if not other.pilot and entered(other):
                tell_rescue(client, other)
                if other is not client:
                    tell_rescue(other, client)

    def seat_wanted(client):
        # Een uitgenodigde proef (launcher) of testgereedschap (PILOT) neemt geen plek in.
        return (not client.pilot and not client.seated and not client.waiting and client.version is not None
                and (not password or client.authed))

    def entry_deadline(client):
        if client.closing:
            return client.close_deadline
        if not entered(client) and not client.waiting:
            return client.connected_at + args.handshake_timeout
        return None

    def watch_output(client):
        if client.sock not in clients:
            return
        events = selectors.EVENT_READ
        if client.outbox and client.outbox[0][0] <= time.monotonic():
            events |= selectors.EVENT_WRITE
        if sel.get_key(client.sock).events != events:
            sel.modify(client.sock, events, client)

    def queue_output(client, text, due, scope=None):
        if client.sock not in clients or client.closing:
            return
        try:
            data = text.encode("ascii")
        except UnicodeEncodeError:
            drop(client, "envoi non ASCII")
            return
        if client.output_bytes + len(data) > MAX_OUTPUT:
            drop(client, f"file d'envoi superieure a {MAX_OUTPUT} octets")
            return
        if client.outbox:
            due = max(due, client.outbox[-1][0])
        client.outbox.append((due, memoryview(data), scope))
        client.output_bytes += len(data)
        watch_output(client)

    def write_ready(client):
        # Un budget par tour laisse les autres sockets progresser, meme sous une rafale.
        budget = WRITE_BATCH
        while client.outbox and client.outbox[0][0] <= time.monotonic() and budget > 0:
            due, data, scope = client.outbox[0]
            if scope is not None:
                scene, target_visit, source, source_visit, encounter_scope = scope
                now = time.monotonic()
                # Une rencontre peut se fermer sans changement de carte, alors que le
                # recepteur n'a pas encore vu ENCOFF et accepterait l'ancien impact.
                attempt_closed = encounter_scope is not None and (
                    not encounter_scope[0].members or encounter_scope[0].attempt != encounter_scope[1])
                if (attempt_closed or client.scene_since != target_visit or not in_scene(client, scene, now)
                        or (source is not None and (source.sock not in clients or source.scene_since != source_visit
                                                   or not in_scene(source, scene, now)))):
                    client.outbox.popleft()
                    client.output_bytes -= len(data)
                    budget -= len(data)
                    continue
            try:
                sent = client.sock.send(data[:budget])
            except BlockingIOError:
                break
            except OSError as exc:
                drop(client, f"erreur d'envoi {exc}", announce=not client.closing)
                return
            if sent == 0:
                drop(client, "envoi ferme", announce=not client.closing)
                return
            client.output_bytes -= sent
            budget -= sent
            if sent == len(data):
                client.outbox.popleft()
            else:
                # La ligne commencee doit se terminer pour conserver le cadrage TCP.
                client.outbox[0] = (due, data[sent:], None)
        if client.closing and not client.outbox:
            # Alleen onze kant sluiten en blijven lezen : sluiten met ongelezen gegevens breekt de lijn hard af, en dan
            # kan de melding (FULL, DENY, REFUSE) bij de speler verloren gaan. Hij sluit zelf, of close_deadline doet het.
            try:
                client.sock.shutdown(socket.SHUT_WR)
            except OSError:
                drop(client, client.closing, announce=False)
                return
            client.close_deadline = min(client.close_deadline, time.monotonic() + 3.0)
        watch_output(client)

    def send(client, text, always=False, *, scene_source=None, state_scene=None, encounter_scope=None):
        # Un jeu qui n'a pas encore annonce sa version ne recoit rien de la session.
        if not always and not client.pilot and client.version is None:
            return
        # Avec un mot de passe, rien de la session avant une reponse juste au defi.
        if not always and password and not client.authed:
            return
        if not always and client.waiting:
            return
        due = time.monotonic()
        if args.lag > 0 or args.jitter > 0:
            due += (args.lag + random.uniform(0.0, args.jitter)) / 1000.0
        scope = None
        if scene_source is not None:
            scope = (scene_source.scene, client.scene_since, scene_source, scene_source.scene_since, encounter_scope)
        elif state_scene is not None:
            scope = (state_scene, client.scene_since, None, None, None)
        queue_output(client, text, due, scope)

    def flush_lagged():
        now = time.monotonic()
        nxt = None
        for c in list(clients.values()):
            watch_output(c)
            if c.outbox and c.outbox[0][0] > now and (nxt is None or c.outbox[0][0] < nxt):
                nxt = c.outbox[0][0]
        return nxt

    def close_after(client, text, why):
        # Finir les lignes deja commencees avant le refus, sans attendre --lag.
        now = time.monotonic()
        client.outbox = collections.deque((now, data, scope) for _, data, scope in client.outbox)
        client.pending.clear()
        queue_output(client, text, now)
        if client.sock in clients:
            client.closing = why
            client.close_deadline = now + args.handshake_timeout

    def refuse(client, version):
        n = refusals.get(client.peer[0], 0) + 1
        refusals[client.peer[0]] = n
        if n <= 3 or n % 100 == 0:
            got = f"version {version}" if version is not None else "sans version (plugin plus ancien)"
            log(f"joueur {client.pid} refuse : {got}, relais v{proto} (refus n.{n} depuis {client.peer[0]})")
        close_after(client, f"REFUSE {proto}\n", "version differente")

    denials = {}  # adresse -> nombre de mots de passe refuses (journal limite)

    def deny(client, why):
        n = denials.get(client.peer[0], 0) + 1
        denials[client.peer[0]] = n
        if n <= 3 or n % 100 == 0:
            log(f"joueur {client.pid} refuse : {why} (refus n.{n} depuis {client.peer[0]})")
        close_after(client, "DENY\n", "mot de passe refuse")

    # Werelden van spelers die weg zijn : (adres, spelernummer) -> MoonWorld, terug bij opnieuw verbinden.
    absent_worlds = {}

    def world_of(client):
        if client.world is None:
            key = (client.peer[0], client.pid)
            if key not in absent_worlds:
                # Ander spelernummer dan voorheen (laagste vrije) : op het adres, als dat eenduidig is.
                same = [k for k in absent_worlds if k[0] == key[0]]
                key = same[0] if len(same) == 1 else None
            client.world = absent_worlds.pop(key, None) or MoonWorld()
        return client.world

    def note_known(client, h):
        # Begrensd : steeds nieuwe FLAGR 1 / FLAGR 0 van een ander mag dit niet laten groeien.
        known = world_of(client).known
        if len(known) < MAX_MOON_FLAGS:
            known.add(h)

    def other_worlds(world):
        found = [c.world for c in clients.values() if c.world is not None and not c.pilot]
        return [w for w in found + list(absent_worlds.values()) if w is not world]

    def moon_flag_reset(client, h, now):
        # Wie deze vlag nog op 1 heeft, stuurt hem bij de volgende hersynchronisatie opnieuw : die 1 is oud,
        # tot hij daar zelf op 0 is geweest. Een nieuwe kill geeft daar altijd eerst een FLAGR 0.
        world = world_of(client)
        world.known.discard(h)
        world.stale.pop(h, None)
        sure = world.moon is None or now - world.moon_at < MOON_WINDOW_S
        for other in other_worlds(world):
            if h in other.known:
                other.stale[h] = [world, now, sure]

    def moon_flag_is_old(client, h, now):
        world = world_of(client)
        mark = world.stale.get(h)
        if mark is None:
            return False
        if mark[2] or now - mark[1] < MOON_WINDOW_S:
            return True
        # Geen gedaalde timer bij de FLAGR 0 : geen bloedmaan maar een geladen save, dus gewoon weer delen.
        del world.stale[h]
        return False

    def world_regrew(client, value, absolute):
        """Echte bloedmaan : de timer liep vol en de tijd loopt door. Doodgaan of een oudere save laden zet de timer ook terug,
        maar dan blijft alles weg. Voor moon_timer aanroepen : die bewaart de nieuwe timer. De tweede speler heeft zijn
        bloedmaan kort na de eerste (moon_old) : toen is al gewist, wat sindsdien omging blijft om."""
        nonlocal regrown_at
        world = world_of(client)
        before, world.absolute = getattr(world, "absolute", None), absolute
        if world.moon_old:
            return False   # ook als hij dagen weg was : zijn bloedmaan hoort bij die waarvoor al gewist is
        if (world.moon is None or world.moon < MOON_FULL or not value < MOON_FRESH or before is None or absolute < before):
            return False
        if regrown_at is not None and 0.0 <= absolute - regrown_at < 360.0:
            return False
        regrown_at = absolute
        return True

    def moon_timer(client, value, now):
        """Nieuwe timer van een speler ; True als het bij hem net bloedmaan is geweest."""
        world = world_of(client)
        before, first = world.moon, client.moon is None
        client.moon = world.moon = value
        if before is None or value >= before - MOON_DROP or value >= MOON_FRESH:
            if world.moon_old and any(c.moon is not None and not world_of(c).moon_old and value <= c.moon
                                      for c in clients.values() if c is not client):
                world.moon_old = False
            return False
        caught_up = world.moon_old
        world.moon_old = False
        world.moon_at = now
        world.stale.clear()
        if first:
            return True   # daling tijdens de afwezigheid : zegt niets over de anderen
        for other in other_worlds(world):
            for mark in other.stale.values():
                if mark[0] is world and now - mark[1] < MOON_WINDOW_S:
                    mark[2] = True
            if not caught_up and other.moon is not None and other.moon > value + MOON_DROP:
                other.moon_old = True
        log(f"joueur {client.pid} : bloedmaan, timer {before:.1f} -> {value:.1f}")
        return True

    def time_for(recipient, payload):
        # Meteo de la session : celle du joueur de plus petit identifiant (pas celle du
        # joueur qui mene l'heure, qui change sans cesse : un suiveur qui force la meteo
        # recue l'annoncerait a son tour et elle ne changerait plus jamais). Ce joueur-la
        # recoit -1 : il garde la meteo de son propre monde.
        players = [c for c in clients.values() if not c.pilot and c.weather is not None]
        fields = payload.split()
        authority = min(players, key=lambda c: c.pid) if players else None
        # Aucun joueur de reference en ligne (serveur relance) : pas de meteo a imposer.
        fields[2] = "-1" if authority is None or recipient is authority else str(authority.weather)
        # Climat : celui de la reference (le plugin ne suit sa meteo que dans le meme climat) ;
        # jamais celui d'un autre joueur. Seulement apres le minuteur (4e valeur).
        fields = fields[:4]
        if len(fields) == 4 and authority is not None and recipient is not authority and authority.climate is not None:
            fields.append(str(authority.climate))
        return f"TIME 0 {' '.join(fields)}\n"

    # Laatste stand van elk Goddelijk Beest (DROT) : HashId -> (speler, regel). Wie zijn spel herstart, krijgt hem
    # met STATE terug ; leeg zodra beide spelers weg zijn (het spel bewaart die stand zelf ook niet).
    beast_angles = {}

    # Arbitrage du role des ennemis (NOTES 6.00). Pour chaque ennemi annonce, le serveur garde la derniere
    # distance de chaque joueur (EMTX de celui qui fait foi, EDST de celui qui suit) et donne la main au plus
    # proche, avec une marge : le proprietaire la garde tant que l'autre n'est pas plus pres de LEASE_MARGIN.
    # Il l'annonce a tous : EOWN <joueur qui fait foi> <hachage> <numero du bail>, a chaque changement et
    # chaque seconde. Avant, chaque jeu decidait seul, avec la distance souvent perimee de l'autre : les deux
    # pouvaient se suivre l'un l'autre (essai gl4) ou se passer la main plusieurs fois par seconde (gd4).
    leases = {}  # (carte, hachage) -> Lease
    rune_owners = {}  # (scene, HashId) -> (speler, soort, tijd), zie rune_allowed

    class Lease:
        __slots__ = ("owner", "epoch", "reports", "since", "enemy", "enemy_at", "warp_at", "moods", "hits", "boss", "first",
                     "attack_at", "attack_slot", "attack_end", "attack_max", "place", "place_at")

        def __init__(self):
            self.warp_at = None  # debut de la teleportation annoncee par le proprietaire (EAS Warp_Disappear)
            self.owner = None
            self.epoch = 0
            self.reports = {}  # joueur -> (distance, instant)
            self.since = 0.0   # instant ou le bail a ete donne
            self.enemy = None  # position de l'ennemi annoncee par le proprietaire (EMTX) et son instant
            self.enemy_at = 0.0
            self.moods = {}    # joueur -> Mood
            self.hits = {}     # joueur -> wanneer zijn klap leven kostte (LIFE)
            self.boss = False
            self.first = False  # eerste toewijzing : nog niemand volgde deze vijand
            self.attack_at = self.attack_end = None  # lopende aanval van de leidende kopie, en einde van de vorige
            self.attack_slot = 0
            self.attack_max = AGGRO_ATTACK_MAX
            self.place, self.place_at = None, 0.0  # als enemy, maar blijft bij een wissel staan (lease_crowd)

    def in_scene(client, scene, now):
        return scene is not None and client.scene == scene and now - client.scene_at < SCENE_POSE_LIFETIME

    def lease_distances(lease, fresh, players, now):
        """NOTES 6.11 : distances calculees par le serveur, depuis la position de l'ennemi annoncee par celui qui fait
        foi et la derniere position de chaque joueur. Les distances annoncees par les jeux ne sont pas comparables
        pour un ennemi rapide : celui qui suit mesure sa copie, en retard (essai gf4). Seulement pour les joueurs qui
        ont annonce l'ennemi (un joueur dans un autre lieu n'a pas les memes coordonnees) ; sinon, leurs distances."""
        if (lease.owner not in fresh or lease.enemy is None
                or lease.enemy_at < players[lease.owner].scene_since or now - lease.enemy_at > LEASE_FRESH):
            return fresh, False
        return {pid: math.dist(players[pid].pos, lease.enemy) for pid in fresh}, True

    def lease_broadcast(scene, h, lease, source, now):
        line = f"EOWN {lease.owner} {h:08x} {lease.epoch} {scene}\n"
        for other in list(clients.values()):
            if not other.pilot and in_scene(other, scene, now):
                send(other, line, scene_source=source)

    def lease_stopped(client, now):
        """Zijn vijanden bewegen nu niet, of niet met hem mee : geef de leiding aan een speler die wel bezig is."""
        return client.halted or client.dead or now - client.scene_at > LEASE_SILENT

    def lease_watch(now):
        """Speler stopt of gaat verder : zijn vijanden meteen opnieuw verdelen, niet pas bij het volgende bericht."""
        for client in list(clients.values()):
            if client.pilot or client.scene is None or lease_stopped(client, now) == client.stopped:
                continue
            client.stopped = not client.stopped
            client.stops = getattr(client, "stops", 0) + 1
            if client.stops <= 100:
                why = "menu of tussenfilm" if client.halted else "dood" if client.dead else "geen pose"
                log(f"joueur {client.pid} : wereld {'staat stil (' + why + '), vijanden naar de ander' if client.stopped else 'loopt weer'}")
            for key, lease in list(leases.items()):
                if key[0] == client.scene and leases.get(key) is lease:
                    lease_decide(key, lease, now)

    def lease_decide(key, lease, now, resend=False):
        scene, h = key
        players = {c.pid: c for c in clients.values() if not c.pilot and in_scene(c, scene, now)}
        fresh = {pid: d for pid, (d, t) in lease.reports.items()
                 if pid in players and t >= players[pid].scene_since and now - t <= LEASE_FRESH}
        if not fresh:
            return
        fresh, computed = lease_distances(lease, fresh, players, now)
        # Wie stilstaat (menu, laadscherm, dood) leidt niet zolang een ander wel bezig is. Staat iedereen stil, dan verandert er niets.
        moving = [pid for pid in fresh if not lease_stopped(players[pid], now)]
        busy = moving or list(fresh)
        owner = lease.owner
        level = {pid: lease.moods[pid].read(now, players[pid].scene_since) if pid in lease.moods else None for pid in fresh}
        for pid in fresh:
            mood = lease.moods.get(pid)
            if level[pid] == CALM and not players[pid].wants:
                level[pid] = None  # oudere plugin : als volger zegt hij niets meer ; ook als leider niet, anders heen en weer
            elif (pid == owner and players[pid].wants and now - lease.since >= LEASE_HOLD
                    and (mood is None or mood.level is None)):
                level[pid] = CALM  # leidt al even en de vijand reageerde nog nergens op
        hit = {pid for pid in fresh if lease.hits.get(pid, float("-inf")) >= max(players[pid].scene_since, now - AGGRO_HIT)}
        # Essai gf4 (NOTES 6.10) : pour un ennemi rapide, les distances d'un meme joueur sautent de plusieurs metres
        # selon qu'il mesure sa copie suivie (en retard) ou l'ennemi qui fait foi chez lui ; la marge ne suffisait
        # pas, la main changeait plusieurs fois par seconde. Le proprietaire a jour la garde LEASE_HOLD secondes.
        current = owner in fresh and lease.since >= players[owner].scene_since
        fight = owner in hit or level.get(owner) == FIGHT
        hold = LEASE_HOLD if not fight else (AGGRO_BOSS if lease.boss else AGGRO_FIGHT)[0]
        if not fight and not hit and min(fresh.values()) > AGGRO_SHARE:
            hold = max(hold, LEASE_HOLD_FAR)
        # Nooit wisselen midden in een aanval of combo.
        attack = ((lease.attack_at is not None and now - lease.attack_at < lease.attack_max)
                  or (lease.attack_end is not None and now - lease.attack_end < AGGRO_PAUSE))
        settling = lease.first and now - lease.since < LEASE_FIRST
        held = current and (not moving or owner in moving and (now - lease.since < hold and not settling or attack))
        # Essai aim2 (Fleau du vent, chateau) : la main passee pendant une teleportation laissait le Fleau
        # invisible chez les deux joueurs (la copie qui suivait avait rejoue « Warp_Disappear » sans que son IA
        # soit en teleportation, et ne reapparaissait jamais). Pas de passage avant la reapparition.
        held = held or (current and lease.warp_at is not None and now - lease.warp_at < LEASE_WARP_HOLD)
        best, why = owner, None
        if not current or (not held and owner not in busy):
            best, why = min(busy, key=lambda pid: (fresh[pid], pid)), "eerste" if owner is None else "vorige is weg of staat stil"
        elif not held and len(busy) > 1:
            best, why = aggro_choice(owner, {pid: fresh[pid] for pid in busy}, level, hit, lease_crowd(key, lease, busy, now) if fight else None,
                                     lease.boss, lease.attack_end is not None or now - lease.since >= AGGRO_TURN_MAX)
        if why is not None:
            # Numero pris dans un compteur commun a tous les ennemis : un ennemi oublie puis revu repart plus
            # haut, jamais a 1 (sinon le plugin, qui ignore un bail plus ancien, le refusait ; relecture Codex).
            lease_epoch[0] += 1
            if owner is not None:
                lease.enemy = None
            lease.first = owner is None
            lease.owner = best
            lease.epoch = lease_epoch[0]
            lease.since = now
            lease.attack_at = lease.attack_end = lease.warp_at = None
            lease_changes[0] += 1
            if lease_changes[0] <= 200 or lease_changes[0] % 200 == 0:
                where = ", ".join(f"J{pid} {d:.1f} m" for pid, d in sorted(fresh.items()))
                log(f"ennemi {h:08x} : la main passe a J{best} (bail n.{lease.epoch} ; {where}"
                    f"{', calculees par le serveur' if computed else ''} ; reden : {why})")
            lease_broadcast(scene, h, lease, players[best], now)
        elif resend:
            lease_broadcast(scene, h, lease, players[owner], now)

    lease_changes = [0]
    lease_epoch = [0]

    def lease_report(client, h, dist, now, enemy=None):
        if client.pilot or not in_scene(client, client.scene, now) or not (0.0 <= dist < 100000.0):
            return
        key = (client.scene, h)
        lease = leases.get(key)
        if lease is None:
            if len(leases) >= MAX_LEASES:
                return
            lease = leases[key] = Lease()
        lease.reports[client.pid] = (dist, now)
        # Position de l'ennemi : seulement celle de son proprietaire (ou du premier qui l'annonce).
        if enemy is not None and lease.owner in (None, client.pid):
            lease.enemy, lease.enemy_at = enemy, now
            lease.place, lease.place_at = enemy, now
        lease_decide(key, lease, now)

    def lease_crowd(key, lease, busy, now):
        """Hoeveel andere vijanden vlakbij vechten al met elke speler ? Een vijand die net naar iemand overging, telt meteen
        mee, ook voor diens eerste EMTX : anders springt een hele groep in een keer naar dezelfde speler."""
        crowd = dict.fromkeys(busy, 0)
        for other_key, other in leases.items():
            if (other_key[0] == key[0] and other is not lease and other.owner in crowd
                    and other.place is not None and lease.place is not None and now - other.place_at <= LEASE_FRESH
                    and math.dist(other.place, lease.place) <= AGGRO_TAKE):
                mood = other.moods.get(other.owner)
                level = (mood.read(now) if mood else None) or CALM
                if level == FIGHT or now - other.hits.get(other.owner, float("-inf")) < AGGRO_HIT or (level == SEEN and now - other.since < AGGRO_FIGHT[0]):
                    crowd[other.owner] += 1
        return crowd

    def lease_mood(client, h, sequence, now, boss=None):
        """EAS van de leider of EWNT van de volger : wat weet deze vijand in het spel van deze speler ?"""
        lease = leases.get((client.scene, h))
        if lease is None or client.pilot:
            return
        if boss is not None:
            lease.boss = boss
        mood = lease.moods.get(client.pid)
        if mood is None or mood.at < client.scene_since:
            mood = lease.moods[client.pid] = Mood(now)
        mood.note(sequence, now)

    def lease_hit(client, h, now):
        """LIFE : in het spel van deze speler verloor de vijand leven, dus deze speler raakte hem."""
        key = (client.scene, h)
        lease = leases.get(key)
        if lease is not None and not client.pilot:
            lease.hits[client.pid] = now
            lease_decide(key, lease, now)

    def lease_animation(client, h, sequence, slot, now):
        """EAS du proprietaire : une teleportation commencee garde la main jusqu'a la reapparition."""
        lease = leases.get((client.scene, h))
        if lease is None or lease.owner != client.pid:
            return
        if aggro_kind(sequence) == "aanval":
            lease.attack_at, lease.attack_slot, lease.attack_end = now, slot, None
            lease.attack_max = AGGRO_ATTACK_LONG.get(sequence, AGGRO_ATTACK_MAX)
        elif lease.attack_at is not None and slot == lease.attack_slot:
            lease.attack_at, lease.attack_end = None, now
        if sequence.startswith("Warp_Disappear"):
            lease.warp_at = now
        elif lease.warp_at is not None and not sequence.startswith("Warp_Disappear"):
            lease.warp_at = None

    # Un envoi peut deconnecter un client trop lent (send -> drop), qui retire alors ses distances et des
    # baux pendant qu'on les parcourt : chaque bail est revu seulement s'il existe encore, et les retraits
    # ne lèvent pas d'erreur (relecture Codex : KeyError qui arretait le relais).
    def lease_tick(now):
        for key, lease in list(leases.items()):
            if leases.get(key) is not lease:
                continue
            for pid, (_, t) in list(lease.reports.items()):
                if now - t > LEASE_FORGET:
                    lease.reports.pop(pid, None)
            if not lease.reports:
                leases.pop(key, None)
                continue
            lease_decide(key, lease, now, resend=True)

    # Rencontres communes (docs/FIN_DU_JEU.md) : un ennemi de quete protege (Fleaux, Ganon, Lynel de quete...) ne
    # partage ses degats qu'entre joueurs reellement presents dans la meme carte au meme moment.
    #   ENC <hachage> <vie> <max> [carte] presence ou retrait (0 0)
    #   ENCON 0 <hachage> <tentative> <vie de depart> <carte>   rencontre ouverte (au moins deux joueurs presents)
    #   ENCD <joueur> <hachage> <tentative> <degats> <carte>    degats d'un joueur, pour cette tentative seulement
    #   ENCOFF 0 <hachage> <tentative> <carte>                  rencontre fermee (depart, mort, deconnexion)
    # Rien n'est garde pour un joueur absent ni rejoue a une tentative suivante.
    beast_hash = 0x9b3e2eff
    encounters = {}  # (carte, hachage) -> Encounter
    encounter_attempt = [0]

    class Encounter:
        __slots__ = ("present", "attempt", "members", "beast_eyes")

        def __init__(self):
            self.present = {}  # joueur -> (instant, vie, max, masque de la Bete ou None)
            self.attempt = 0
            self.members = frozenset()
            self.beast_eyes = None

    def encounter_members(key, enc, now):
        scene, _ = key
        return [c for c in clients.values() if not c.pilot and c.pid in enc.present and in_scene(c, scene, now)
                and enc.present[c.pid][0] >= c.scene_since and now - enc.present[c.pid][0] <= ENCOUNTER_FRESH]

    def encounter_progress(h, report):
        _, life, maximum, eyes = report
        if h == 0x067c1183 and maximum == 8000:
            return maximum, life <= 4000
        if h == beast_hash:
            return maximum, life, eyes
        return maximum, None

    def encounter_update(key, enc, now):
        scene, h = key
        available = encounter_members(key, enc, now)
        groups = {}
        for c in available:
            progress = encounter_progress(h, enc.present[c.pid])
            groups.setdefault(progress, []).append(c)
        members = [c for c in available if (c.pid, c.scene_since) in enc.members]
        if len(members) >= 2:
            # Un seuil de phase ou un coup peut etre releve une trame plus tard chez
            # le partenaire. On controle l'admission sans interrompre ces membres.
            progress = {encounter_progress(h, enc.present[c.pid]) for c in members}
            if len(progress) == 1:
                members = groups[next(iter(progress))]
        else:
            members = max(groups.values(), key=len, default=[])
        roster = frozenset((c.pid, c.scene_since) for c in members) if len(members) >= 2 else frozenset()
        if roster == enc.members:
            return
        previous, enc.members = enc.members, roster
        previous_attempt = enc.attempt
        enc.beast_eyes = enc.present[members[0].pid][3] if roster else None
        if roster:
            encounter_attempt[0] += 1
            enc.attempt = encounter_attempt[0]
        attempt = enc.attempt
        if previous:
            log(f"rencontre {h:08x} fermee (tentative n.{previous_attempt})")
            for c in list(clients.values()):
                if c.sock in clients and (c.pid, c.scene_since) in previous and in_scene(c, scene, now):
                    send(c, f"ENCOFF 0 {h:08x} {previous_attempt} {scene}\n", state_scene=scene)
        if roster and enc.members == roster and enc.attempt == attempt:
            baseline = min(enc.present[c.pid][1] for c in members)
            log(f"rencontre {h:08x} ouverte ({', '.join(f'J{c.pid}' for c in members)}), tentative n.{attempt}, vie {baseline}")
            for c in members:
                if enc.members != roster or enc.attempt != attempt:
                    break
                send(c, f"ENCON 0 {h:08x} {attempt} {baseline} {scene}\n", state_scene=scene)

    def encounter_report(client, h, life, max_life, now, eyes=None):
        if client.pilot or not in_scene(client, client.scene, now):
            return
        key = (client.scene, h)
        enc = encounters.get(key)
        if life == 0 and max_life == 0:
            if enc is not None and enc.present.pop(client.pid, None) is not None:
                encounter_update(key, enc, now)
            return
        if not (0 < life <= max_life < 10**8):
            return
        if enc is None:
            if len(encounters) >= MAX_LEASES:
                return
            enc = encounters[key] = Encounter()
        if client.pid not in enc.present:
            log(f"joueur {client.pid} : present dans la rencontre {h:08x} ({life}/{max_life} PV, {client.scene})")
        enc.present[client.pid] = (now, life, max_life, eyes)
        encounter_update(key, enc, now)
        if h == beast_hash:
            available = encounter_members(key, enc, now)
            mixed = len({enc.present[c.pid][3] is None for c in available}) > 1
            for c in available:
                if mixed and c.beast_cap and not c.beast_mixed:
                    send(c, "BEASTMIX\n", state_scene=key[0])
                c.beast_mixed = mixed

    def encounter_damage(client, h, attempt, damage, now, eye=None):
        key = (client.scene, h)
        enc = encounters.get(key)
        if enc is None or (eye is None and not 0 < damage < 10**8):
            return
        encounter_update(key, enc, now)
        if enc.attempt != attempt or (client.pid, client.scene_since) not in enc.members:
            log(f"joueur {client.pid} : degats {damage} PV sur {h:08x} ecartes "
                f"(tentative {attempt}, en cours {enc.attempt}, membre {(client.pid, client.scene_since) in enc.members})")
            return
        if eye is not None:
            if h != beast_hash or not 0 <= eye < 17 or enc.beast_eyes is None or not enc.beast_eyes & (1 << eye):
                return
            enc.beast_eyes &= ~(1 << eye)
            event = f"ENEYE {client.pid} {h:08x} {attempt} {eye} {client.scene}\n"
        elif enc.beast_eyes is None:
            event = f"ENCD {client.pid} {h:08x} {attempt} {damage} {client.scene}\n"
        else:
            return
        targets = []
        for c in list(clients.values()):
            if enc.attempt != attempt or (client.pid, client.scene_since) not in enc.members:
                break
            if c is not client and c.sock in clients and (c.pid, c.scene_since) in enc.members:
                send(c, event, scene_source=client, encounter_scope=(enc, attempt) if eye is not None else None)
                targets.append(f"J{c.pid}")
        label = f"oeil {eye:02d}" if eye is not None else f"degats {damage} PV"
        log(f"joueur {client.pid} : {label} sur {h:08x}, tentative n.{attempt} -> {', '.join(targets) or 'personne'}")

    def encounter_leave(client, now):
        for key, enc in list(encounters.items()):
            if encounters.get(key) is enc and enc.present.pop(client.pid, None) is not None:
                encounter_update(key, enc, now)

    def encounter_tick(now):
        for key, enc in list(encounters.items()):
            if encounters.get(key) is not enc:
                continue
            for pid, (t, *_progress) in list(enc.present.items()):
                if now - t > ENCOUNTER_FRESH or not any(c.pid == pid for c in clients.values()):
                    enc.present.pop(pid, None)
            encounter_update(key, enc, now)
            if not enc.present:
                encounters.pop(key, None)

    ruta = RutaTelemetry(clients, entered, send) if ruta_enabled else None

    def drop(client, why, announce=True):
        nonlocal clock_owner
        if client.sock not in clients:
            return
        if client.seated:
            left.append((client.nickname, client.peer[0], time.monotonic() + SEAT_KEEP))
        if not client.pilot and announce:
            log(f"joueur {client.pid} deconnecte ({why}), {client.count} positions recues, derniere {client.last}")
        sel.unregister(client.sock)
        client.sock.close()
        del clients[client.sock]
        if client.gone and client.scene == OPEN_WORLD:
            gone_left.append((time.monotonic() + GONE_LEFT_S, client.gone, client.pos, client.nickname))
        if client.world is not None and not client.pilot:
            absent_worlds[(client.peer[0], client.pid)] = client.world
            while len(absent_worlds) > MAX_ABSENT_WORLDS:
                del absent_worlds[next(iter(absent_worlds))]
        client.outbox.clear()
        client.output_bytes = 0
        client.pending.clear()
        if ruta is not None:
            ruta.disconnect(client)
        if ledger is not None and announce and entered(client):
            ledger.disconnect(client)
        # Rencontres communes : le partenaire restant reprend son combat seul (ENCOFF).
        encounter_leave(client, time.monotonic())
        if clock_owner is client:
            clock_owner = None
        for key in [k for k, owner in rune_owners.items() if owner[0] == client.pid]:
            del rune_owners[key]  # vastgehouden met Magnesis of Stasis : meteen vrij voor de ander
        # Ennemis qu'il tenait : la main passe tout de suite a un joueur encore en ligne.
        for key, lease in list(leases.items()):
            if leases.get(key) is not lease:
                continue
            lease.reports.pop(client.pid, None)
            lease.moods.pop(client.pid, None)
            lease.hits.pop(client.pid, None)
            if not lease.reports:
                leases.pop(key, None)
            elif lease.owner == client.pid:
                # Personne d'autre n'a de distance fraiche : plus de proprietaire, le prochain qui annonce
                # l'ennemi le prend (relecture Gemini).
                lease.owner = None
                lease.enemy = None
                lease_decide(key, lease, time.monotonic())
        if not any(not c.pilot and entered(c) for c in clients.values()):
            beast_angles.clear()
        # Un jeu refuse n'est jamais entre dans la session : rien a annoncer aux autres.
        if client.pilot or not announce or not entered(client):
            return
        for other in list(clients.values()):
            other.tpq_last = (None, 0.0)   # wie terugkomt, kent de vraag van daarnet niet meer
            send(other, f"BYE {client.pid}\n")
        for other in list(clients.values()):
            # Een speler die opnieuw binnenkwam terwijl zijn oude lijn nog openstond, heeft nu weer een unieke bijnaam.
            if not other.pilot and other.nickname and other.nickname == client.nickname and entered(other):
                for target in list(clients.values()):
                    if not target.pilot and entered(target):
                        tell_rescue(target, other)

    ticks = 0
    last_lease_tick = time.monotonic()
    while not stop_requested.is_set():
        # Etat complet demande par un joueur : 100 lignes par quart de seconde, pour
        # ne pas deborder la file de reception du plugin (vidée a ~500 drapeaux/s).
        now = time.monotonic()
        for c in list(clients.values()):
            deadline = entry_deadline(c)
            if deadline is not None and now >= deadline:
                drop(c, "delai d'entree depasse", announce=False)
                continue
            if c.waiting and not c.closing and now - c.waiting_since >= 1.0:
                seat_check(c, now)
            if c.pending and not c.closing and now >= c.next_state_at:
                # Les entrees mutables sont relues avant la mise en file. Une lune
                # de sang ou un coup a pu changer l'etat depuis la demande.
                batch = []
                for _ in range(STATE_BATCH):
                    if not c.pending:
                        break   # klaar, of send() verbrak deze speler (wachtrij vol) en maakte de lijst leeg
                    kind, h = c.pending.popleft()
                    if kind == "FLAG" or (kind == "FLAGR" and h in moon_flags):
                        batch.append(f"{kind} 0 {h:08x} 1\n")
                        if kind == "FLAGR" and not c.pilot:
                            note_known(c, h)
                    elif kind == "LIFE":
                        scene, enemy = h
                        if h not in lives or c.state_scene_since != c.scene_since or not in_scene(c, scene, now):
                            continue
                        if batch:
                            send(c, "".join(batch))
                            batch.clear()
                        # Une entree spatiale par envoi pour ne terminer que la ligne TCP deja commencee.
                        send(c, f"LIFE 0 {enemy:08x} {lives[h]} {scene}\n", state_scene=scene)
                    elif kind == "QRWD":
                        batch.append(f"QRWD 0 {quest_rewards[h[0]][1][h[1]]}\n")
                    elif kind == "TIME" and last_time and c is not clock_owner:
                        batch.append(time_for(c, last_time))
                    elif kind == "DROT" and h in beast_angles:
                        batch.append(f"DROT {beast_angles[h][0]} {beast_angles[h][1]}\n")
                    elif kind == "TREE" and h in felled:
                        batch.append(f"TREE 0 {felled[h]}\n")
                    elif kind == "TRNK" and h in felled and h in no_trunk:
                        batch.append(f"TRNK 0 {h:08x}\n")
                    elif kind == "ODEL" and broken.get(h) in (OPEN_WORLD, c.scene):
                        batch.append(f"ODEL 0 {h:08x} 1\n")
                    elif kind == "TRCH":
                        until, message = fires.get(h, (0.0, ""))
                        if now < until:
                            batch.append(f"TRCH 0 {message}\n")
                    elif kind == "FLAGL":
                        until, message = picked.get(h, (0.0, ""))
                        if now < until:
                            batch.append(f"FLAGL 0 {message}\n")
                    elif kind == "GONE":
                        batch.append(GONE_CLEAR)
                    elif kind == "STATEEND":
                        batch.append(f"STATEEND {len(flags) + len(moon_flags)}\n")
                c.next_state_at = now + STATE_INTERVAL
                if batch:
                    send(c, "".join(batch))
        lease_watch(now)
        ticks += 1
        if ticks % STATE_SAVE_TICKS == 0 if save_retry_at is None else now >= save_retry_at:
            save_state()
        if now - last_lease_tick >= LEASE_RESEND:
            last_lease_tick = now
            lease_tick(now)
            encounter_tick(now)
        timeout = 0.25
        for c in clients.values():
            deadline = entry_deadline(c)
            if deadline is not None:
                timeout = min(timeout, max(0.0, deadline - time.monotonic()))
            if c.pending and not c.closing:
                timeout = min(timeout, max(0.0, c.next_state_at - time.monotonic()))
        nxt = flush_lagged()
        if nxt is not None:
            timeout = min(timeout, max(0.0, nxt - time.monotonic()))
        for key, events in sel.select(timeout=timeout):
            if key.data is None:
                try:
                    sock, peer = key.fileobj.accept()
                except OSError:
                    continue
                if (len(clients) >= MAX_CLIENTS
                        or sum(c.peer[0] == peer[0] for c in clients.values()) >= MAX_CLIENTS_PER_IP):
                    sock.close()
                    continue
                try:
                    sock.setblocking(False)
                    sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                    # Lijn weg zonder afscheid (wifi, stroom) : na zo'n 20 s gesloten, ook als er niets te versturen is.
                    sock.setsockopt(socket.SOL_SOCKET, socket.SO_KEEPALIVE, 1)
                    if hasattr(socket, "SIO_KEEPALIVE_VALS"):
                        sock.ioctl(socket.SIO_KEEPALIVE_VALS, (1, 10000, 1000))
                except OSError:
                    sock.close()
                    continue
                client = Client(sock, peer, free_player_id())
                clients[sock] = client
                sel.register(sock, selectors.EVENT_READ, client)
                log(f"joueur {client.pid} connecte depuis {peer[0]}:{peer[1]} ({len(clients)} en ligne)")
                send(client, f"HELLO {client.pid} {proto} {client.challenge} {mod_version}\n", always=True)
                continue

            client = key.data
            if client.sock not in clients:
                continue
            if events & selectors.EVENT_WRITE:
                write_ready(client)
            if client.sock not in clients or not events & selectors.EVENT_READ:
                continue
            try:
                chunk = client.sock.recv(4096)
            except BlockingIOError:
                continue
            except OSError as exc:
                drop(client, client.closing or f"erreur {exc}", announce=not client.closing)
                continue
            if not chunk:
                drop(client, client.closing or "fermeture", announce=not client.closing)
                continue

            if client.closing:
                continue   # weggooien (write_ready)
            client.heard_at = time.monotonic()
            client.buf += chunk
            if len(client.buf) > MAX_PENDING and b"\n" not in client.buf[-MAX_PENDING:]:
                # Aucune ligne du protocole ne depasse quelques centaines d'octets : un client qui envoie
                # sans fin de ligne ferait grossir la memoire du relais sans limite.
                log(f"joueur {client.pid} : plus de {MAX_PENDING} octets sans fin de ligne, liaison fermee")
                drop(client, "ligne trop longue")
                continue
            while b"\n" in client.buf and client.sock in clients and not client.closing:
                raw, client.buf = client.buf.split(b"\n", 1)
                max_line = ruta.max_line if ruta is not None and raw.startswith(b"RUTA ") else MAX_LINE
                if len(raw) > max_line or not raw.isascii():
                    client.bad_lines = getattr(client, "bad_lines", 0) + 1
                    if client.bad_lines <= 5:
                        log(f"joueur {client.pid} : ligne ignoree ({len(raw)} octets, trop longue ou non ASCII)")
                    continue
                parts = raw.decode("ascii").split()
                if client.waiting and parts and parts[0] not in ("VER", "MOD", "AUTH", "PILOT"):
                    # Server vol (seat_check) : bewaren tot de beslissing. De bijnaam zegt wie het is.
                    client.held.append(raw)
                    if len(client.held) > 200:
                        drop(client, "te veel regels tijdens het wachten", announce=False)
                    elif len(parts) == 2 and parts[0] == "NICK" and client.nickname is None:
                        client.nickname = parts[1].lower()
                        seat_check(client, time.monotonic())
                        if client.seated:
                            client.nickname = None  # de bewaarde NICK wordt nu gewoon behandeld en doorgegeven
                    continue
                if len(parts) == 2 and parts[0] == "VER":
                    try:
                        version = int(parts[1])
                    except ValueError:
                        version = -1
                    if version != proto:
                        refuse(client, parts[1])
                        break
                    client.version = version
                    if seat_wanted(client):
                        seat_check(client, time.monotonic())
                    continue
                if len(parts) == 2 and parts[0] == "MOD":
                    # Launcher van de gast bij het testen van de verbinding, dus voor VER en AUTH ; hoogstens een keer
                    # per verbinding. De launcher van de host leest deze regel (PartnerMod.cs) : vorm niet wijzigen.
                    if client.mod is None and valid_mod_version(parts[1]):
                        client.mod = parts[1]
                        log(f"MODVERSION {client.mod}")
                    continue
                if len(parts) == 2 and parts[0] == "AUTH":
                    # Reponse au defi de HELLO. Sans mot de passe, toute reponse est acceptee.
                    if password and not hmac.compare_digest(parts[1].lower().encode("utf-8", "replace"),
                                                            auth_digest(client.challenge, password).encode("ascii")):
                        deny(client, "mauvais mot de passe")
                        break
                    if not client.authed:
                        client.authed = True
                        if password:
                            # Client et non joueur : un outil de test repond au defi avant d'envoyer PILOT.
                            log(f"client {client.pid} : mot de passe accepte")
                        send(client, "WELCOME\n", always=True)
                        if seat_wanted(client):
                            seat_check(client, time.monotonic())
                        elif not client.waiting:
                            greet(client)
                    continue
                if password and not client.authed:
                    # Avec un mot de passe, rien d'autre que VER et AUTH avant une reponse juste.
                    deny(client, f"pas de reponse au defi avant {parts[0] if parts else 'une ligne vide'}")
                    break
                if not client.pilot and client.version is None and parts and parts[0] != "PILOT" and parts[0] != "PAD":
                    # Etat envoye sans VER : plugin d'avant le controle de version.
                    refuse(client, None)
                    break
                if len(parts) == 6 and parts[0] == "PAD":
                    # Outil de test : commande de manette d'un pilote vers un joueur precis.
                    #   PAD <id cible> <boutons hex> <stick x> <stick y> <duree ms>
                    if not valid_pad(parts[1:]):
                        continue
                    for other in list(clients.values()):
                        # cible 0 = tous les autres clients
                        if other is not client and parts[1] in ("0", str(other.pid)):
                            send(other, f"PAD {client.pid} {' '.join(parts[2:])}\n")
                elif parts == ["PILOT"]:
                    # Outil de test : il rend son identifiant de joueur et n'est plus annonce.
                    if not client.pilot:
                        client.pilot = True
                        client.seated = client.waiting = False
                        client.pid = next_pilot_id
                        next_pilot_id += 1
                elif len(parts) == 2 and parts[0] == "NICK" and not client.pilot:
                    # Extension facultative de v7. Le nom appartient à la connexion, pas au profil sauvegardé.
                    if not 2 <= len(parts[1]) <= 192:
                        continue
                    try:
                        raw_name = bytes.fromhex(parts[1])
                        name = raw_name.decode("utf-8")
                    except ValueError:
                        continue
                    if not 1 <= len(name) <= 24 or not name.isprintable() or name.strip() != name:
                        continue
                    token = raw_name.hex()
                    if token != client.nickname:
                        client.nickname = token
                        for other in list(clients.values()):
                            if other is not client and not other.pilot:
                                send(other, f"NICK {client.pid} {token}\n")
                        for other in list(clients.values()):
                            if not other.pilot and entered(other):
                                tell_rescue(other, client)
                elif mail_save_id(client, parts):
                    continue
                elif parts == ["CAP", "MAIL", "1"]:
                    client.mail_cap = True
                    mail_open(client)
                elif parts == ["CAP", "KRST", "1"]:
                    client.reset_cap = True
                    reset_tell(client)
                elif len(parts) == 2 and parts[0] == "KRSD":
                    if reset_tag and parts[1] == reset_tag and client.reset_told and not client.reset_ok:
                        client.reset_ok = True
                        log(f"joueur {client.pid} : begonnen met de {len(blocked_flags)} tegengehouden Koroks, ze tellen nu mee")
                elif len(parts) == 2 and parts[0] == "MACK":
                    if client.mail_key is not None and MAIL_ID.fullmatch(parts[1]):
                        mail_ack(client, parts[1])
                elif len(parts) == 2 and parts[0] == "GIVO":
                    if parts[1].isdigit() and 0 < int(parts[1]) < 2**31:
                        gift_decide(client, int(parts[1]))
                elif ruta is not None and ruta.handle(client, parts):
                    continue
                elif ledger is not None and ledger.handle(client, parts):
                    continue
                elif parts == ["CAP", "BEAST", "1"] and not client.pilot:
                    client.beast_cap = True
                    send(client, "CAP BEAST 1\n")
                elif parts == ["CAP", "WANT", "1"]:
                    client.wants = True
                elif parts == ["CAP", "TREAD", "1"] and not client.pilot:
                    client.dialogue_read_cap = True
                    send(client, "CAP TREAD 1\n")
                elif parts and parts[0] == "TLINE":
                    now = time.monotonic()
                    if client.pilot or len(parts) != 6 or not in_scene(client, parts[5], now):
                        continue
                    conversation, page, bank, label, scene = parts[1:]
                    if not all(token.isascii() and token.isdecimal() and len(token) <= 10
                               and 0 < int(token) <= 0xffffffff for token in (conversation, page)):
                        continue
                    close = bank == label == "-"
                    if not close and (not DIALOGUE_TOKEN.fullmatch(bank) or not DIALOGUE_TOKEN.fullmatch(label)
                                      or label.startswith("Near") or bank.startswith("Demo")):
                        continue
                    key = (client.scene_since, int(conversation), int(page))
                    previous = getattr(client, "dialogue_page", None)
                    if previous is not None and (key < previous[0] or (key == previous[0] and
                            (previous[1] != (bank, label) or now - previous[2] < .45))):
                        continue
                    client.dialogue_page = (key, (bank, label), now)
                    if previous is None or key != previous[0]:
                        log(f"joueur {client.pid} : replique {conversation}/{page} {bank}:{label} ({scene})")
                    for other in list(clients.values()):
                        if other is not client and not other.pilot and in_scene(other, scene, now):
                            send(other, f"TLINE {client.pid} {conversation} {page} {bank} {label} {scene}\n", scene_source=client)
                elif parts and parts[0] == "TREAD":
                    now = time.monotonic()
                    if len(parts) != 5 or not getattr(client, "dialogue_read_cap", False) or not in_scene(client, parts[4], now):
                        continue
                    conversation, page, reveal, scene = parts[1:]
                    if not all(token.isascii() and token.isdecimal() and len(token) <= 10
                               for token in (conversation, page, reveal)):
                        continue
                    key = (client.scene_since, int(conversation), int(page))
                    active = getattr(client, "dialogue_page", None)
                    amount = int(reveal)
                    if amount > 1000 or active is None or active[0] != key or active[1] == ("-", "-"):
                        continue
                    last = getattr(client, "dialogue_read", None)
                    if last is not None and last[0] == key and (amount < last[1] or now - last[2] < .09):
                        continue
                    client.dialogue_read = (key, amount, now)
                    for other in list(clients.values()):
                        if other is not client and getattr(other, "dialogue_read_cap", False) and in_scene(other, scene, now):
                            send(other, f"TREAD {client.pid} {key[1]} {key[2]} {amount} {scene}\n", scene_source=client)
                elif parts and parts[0] == "ENB":
                    if len(parts) != 6 or parts[5] != client.scene or parts[1] != "9b3e2eff":
                        continue
                    try:
                        life, maximum = int(parts[2]), int(parts[3])
                        eyes = int(parts[4], 16)
                    except ValueError:
                        continue
                    if maximum == 8 and 0 < life <= maximum and 0 <= eyes <= 0x3ffff:
                        encounter_report(client, beast_hash, life, maximum, time.monotonic(), eyes)
                elif parts and parts[0] in ("ENC", "ENCD", "ENEYE"):
                    # Rencontre commune : presence ou degats (valeurs entieres bornees, hachage hexadecimal).
                    if len(parts) not in (4, 5) or (len(parts) == 5 and parts[4] != client.scene):
                        continue
                    try:
                        h = int(parts[1], 16)
                        if len(parts[1]) > 8 or not 0 < h <= 0xffffffff:
                            raise ValueError
                        a, b = int(parts[2]), int(parts[3])
                    except (ValueError, IndexError):
                        continue
                    if parts[0] == "ENC":
                        encounter_report(client, h, a, b, time.monotonic())
                    elif parts[0] == "ENEYE":
                        encounter_damage(client, h, a, 1, time.monotonic(), eye=b)
                    else:
                        encounter_damage(client, h, a, b, time.monotonic())
                elif parts and parts[0] in ("RUP", "RUPJ"):
                    # Gedeelde rupees : waarden zijn decimale gehele getallen, volgnr facultatief (nep-client : "RUP 50").
                    if len(parts) not in (2, 3) or not all(len(p) <= 11 and DECIMAL_INTEGER.fullmatch(p) for p in parts[1:]):
                        continue
                    amount = int(parts[1])
                    seq = int(parts[2]) if len(parts) == 3 else None
                    if seq is not None and not 0 < seq < 2**32:
                        continue
                    if parts[0] == "RUPJ":
                        if not 0 <= amount <= MAX_RUPEES:
                            continue
                        before = rupees
                        if rupees is None:
                            rupees = amount
                        elif not getattr(client, "rupee_joined", False) and amount not in rupee_totals:
                            rupees = max(rupees, amount)
                        # Anders : doodgegaan of save geladen ; een oude stand mag uitgaven niet terugdraaien.
                        client.rupee_joined = True
                        log(f"joueur {client.pid} : rupees binnenkomst met {amount}, gedeeld totaal {before} -> {rupees}")
                    else:
                        if abs(amount) > MAX_RUPEES:
                            continue
                        if rupees is None:
                            log(f"joueur {client.pid} : rupees {amount:+d} genegeerd, nog geen gedeelde portemonnee")
                            continue
                        rupees = min(max(rupees + amount, 0), MAX_RUPEES)
                        log(f"joueur {client.pid} : rupees {amount:+d}, gedeeld totaal {rupees}")
                    rupee_totals[rupees] = None
                    rupee_totals.move_to_end(rupees)
                    if len(rupee_totals) > MAX_RUPEE_TOTALS:
                        rupee_totals.popitem(last=False)
                    if seq is not None:
                        client.rupee_ack = seq
                    dirty = True
                    for other in list(clients.values()):
                        if entered(other) and (other is client or getattr(other, "rupee_joined", False)):
                            send(other, f"RUPT {rupees} {getattr(other, 'rupee_ack', 0)}\n")
                elif parts in (["EHLT", "0"], ["EHLT", "1"]):
                    client.halted = parts[1] == "1"
                    lease_watch(time.monotonic())
                elif parts[:1] == ["EWNT"] and len(parts) == 5 and valid_fields("EWNT", parts[1:]):
                    client.wants = True
                    lease_mood(client, int(parts[1], 16), parts[2], time.monotonic(), parts[4] == "1")
                elif parts == ["FRSH"]:
                    client.fresh = not client.pilot
                elif len(parts) == 2 and parts[0] == "REGR" and valid_fields("ODEL", parts[1:]):
                    h = int(parts[1], 16)
                    if client.pilot:
                        continue
                    client.gone.discard(h)
                    if h in felled or broken.get(h) == OPEN_WORLD:
                        if gone_for_other(client, h):
                            client.gone.add(h)
                            send(client, f"TREE 0 {felled[h]}\n" if h in felled else f"ODEL 0 {h:08x} 1\n")
                            if h in felled and h in no_trunk:
                                send(client, f"TRNK 0 {h:08x}\n")
                        else:
                            log(f"joueur {client.pid} : {h:08x} staat er weer, voor allebei")
                            bring_back([h])
                    else:
                        send(client, f"REGR 0 {h:08x}\n")
                elif parts == ["STATE"]:
                    # Le joueur vient d'entrer en jeu : on lui donne tout ce que le serveur sait.
                    client.next_state_at = time.monotonic()
                    client.pending.clear()
                    # Eerst wat er niet meer staat : dat ziet de speler meteen.
                    enter_room(client, client.next_state_at)
                    if client.nickname:   # terug na wegvallen : nu telt deze verbinding, niet zijn vorige
                        gone_left[:] = [entry for entry in gone_left if entry[3] != client.nickname]
                    world_loaded(client)
                    if client.scene == OPEN_WORLD and not client.pilot:
                        client.gone.update(felled, (h for h, scene in broken.items() if scene == OPEN_WORLD))
                    client.pending.append(("GONE", None))
                    client.pending.extend(gone_lines())
                    client.pending.extend(("FLAG", h) for h in sorted(flags) if not withheld(client, h))
                    client.pending.extend(("FLAGR", h) for h in sorted(moon_flags))
                    client.pending.extend(("FLAGL", h) for h in picked)
                    client.state_scene_since = client.scene_since
                    if in_scene(client, client.scene, client.next_state_at):
                        client.pending.extend(("LIFE", key) for key in sorted(lives) if key[0] == client.scene)
                    client.pending.extend(("QRWD", (h, name)) for h, (_, items) in quest_rewards.items() for name in items)
                    if last_time and client is not clock_owner:
                        client.pending.append(("TIME", None))
                    client.pending.extend(("DROT", h) for h in sorted(beast_angles))
                    client.pending.extend(("TRCH", h) for h in fires)
                    client.pending.append(("STATEEND", None))
                    log(f"joueur {client.pid} : etat complet demande, {len(flags)} drapeaux + {len(moon_flags)} de lune de sang a envoyer")
                elif (parts and parts[0] in STATE_FIELDS and 0 <= len(parts) - 1 - STATE_FIELDS[parts[0]] <= OPTIONAL_EXTRA.get(parts[0], 0)
                      and valid_fields(parts[0], parts[1:])):
                    payload = " ".join(parts[1:])
                    target = None
                    if parts[0] in PERSONAL and len(parts) - 1 > STATE_FIELDS[parts[0]]:
                        target = next((c for c in clients.values() if str(c.pid) == parts[-1] and c is not client and entered(c)), None)
                        if target is None:
                            continue   # net vertrokken, of geen geldig nummer
                        parts = parts[:-1]
                        payload = " ".join(parts[1:])
                    if parts[0] == "FLAG":
                        # Drapeau partage passe a 1 chez ce joueur. Le serveur le retient et ne
                        # le retransmet que la premiere fois (le premier qui l'annonce gagne).
                        try:
                            h = int(parts[1], 16)
                        except ValueError:
                            continue
                        if parts[2] != "1":
                            continue
                        if withheld(client, h) or misplaced_flag(h, flags):
                            continue
                        if h in SESSION_FLAGS:
                            # Mort d'un Fleau du chateau : retransmise aux joueurs presents, jamais gardee
                            # ni rejouee apres un chargement (NOTES 6.90).
                            log(f"joueur {client.pid} : drapeau de rencontre du chateau {h:08x} = 1, retransmis sans etre garde")
                        elif h in flags:
                            client.dups += 1
                            continue
                        elif full(flags, MAX_FLAGS, "flags"):
                            continue
                        else:
                            flags.add(h)
                            full(flags, MAX_FLAGS, "flags")
                            dirty = True
                            client.flags += 1
                            if client.flags <= 20 or client.flags % 200 == 0:
                                log(f"joueur {client.pid} : drapeau nouveau n.{client.flags} = {payload} ({len(flags)} en memoire, {client.dups} deja connus)")
                    elif parts[0] == "FLAGL":
                        h = int(parts[1], 16)
                        if parts[2] != "1" or h in blocked_flags:
                            continue
                        remember(picked, MAX_PICKED, h, payload, PICKED_LIFETIME)
                        if h in flags:   # nog blijvend bewaard door een oudere versie
                            flags.discard(h)
                            dirty = True
                        client.picked = getattr(client, "picked", 0) + 1
                        if client.picked <= 20 or client.picked % 200 == 0:
                            log(f"joueur {client.pid} : gepakt of kapot, komt vanzelf terug, n.{client.picked} = {payload}")
                    elif parts[0] == "FLAGR":
                        try:
                            h = int(parts[1], 16)
                        except ValueError:
                            continue
                        if parts[2] == "1":
                            if moon_flag_is_old(client, h, time.monotonic()):
                                client.old_moon = getattr(client, "old_moon", 0) + 1
                                if client.old_moon <= 20 or client.old_moon % 200 == 0:
                                    log(f"joueur {client.pid} : vlag {h:08x} van voor de bloedmaan genegeerd (nr. {client.old_moon})")
                                continue
                            if h in moon_flags:
                                note_known(client, h)
                                client.dups += 1
                                continue
                            if full(moon_flags, MAX_MOON_FLAGS, "moon_flags"):
                                continue
                            moon_flags.add(h)
                            for c in clients.values():
                                if not c.pilot and entered(c):
                                    note_known(c, h)
                            full(moon_flags, MAX_MOON_FLAGS, "moon_flags")
                            dirty = True
                            log(f"joueur {client.pid} : drapeau de lune de sang {h:08x} a 1 ({len(moon_flags)} en memoire)")
                        else:
                            # Remis a zero chez ce joueur (lune de sang, ou rechargement d'une
                            # sauvegarde plus ancienne) : le serveur l'oublie, sans rien imposer
                            # aux autres mondes (decision D6 : le reseau ne remet rien a zero).
                            # Une lune de sang fait revenir les ennemis avec toute leur vie.
                            # Bomen en kapotte voorwerpen niet hier wissen : doodgaan en een oudere save laden geeft
                            # dezelfde regel. De timer in TIME zegt of het echt bloedmaan was.
                            moon_flag_reset(client, h, time.monotonic())
                            if lives:
                                log(f"joueur {client.pid} : lune de sang, {len(lives)} vie(s) d'ennemi oubliee(s)")
                                lives.clear()
                            if h in moon_flags:
                                moon_flags.discard(h)
                                dirty = True
                                log(f"joueur {client.pid} : drapeau de lune de sang {h:08x} oublie ({len(moon_flags)} en memoire)")
                            continue
                    elif parts[0] == "TIME":
                        # Une seule horloge par session, tenue par le serveur : elle ne recule
                        # jamais. Le joueur le plus avance la fait avancer ; un joueur en retard
                        # (jeu en pause : menu, message, chargement) n'est pas ecoute et ne
                        # retient donc pas les autres (decision D5 : pas de pause globale).
                        # Le serveur la redistribue aux autres sous l'identifiant 0.
                        client.times += 1
                        try:
                            hour, days = float(parts[1]), float(parts[2])
                            # Bornes : un compteur de jours enorme rendait l'heure de session infinie, et
                            # elle ne pouvait plus avancer (audit Codex 2026-11-16).
                            if not (0.0 <= hour <= 360.0 and 0.0 <= days < 1e7):
                                continue
                            if len(parts) > 4 and not -2.0 <= float(parts[4]) < MAX_MOON_TIMER:
                                continue
                            if any(abs(int(v)) > MAX_WEATHER for v in (parts[3], *parts[5:6])):
                                continue
                            absolute = days * 360.0 + hour
                            regrown = len(parts) > 4 and world_regrew(client, float(parts[4]), absolute)
                            had_moon = len(parts) > 4 and moon_timer(client, float(parts[4]), time.monotonic())
                            if not client.pilot:
                                client.weather = int(parts[3])
                                if len(parts) > 5:
                                    client.climate = int(parts[5]) if int(parts[5]) >= 0 else None
                        except ValueError:
                            continue
                        if regrown:
                            forget_world_events("bloedmaan")
                        elif had_moon and not client.pilot:
                            # Zijn spel wiste zijn eigen lijst (bloedmaan kort na de ander) : terug wat sindsdien omging.
                            client.pending.extend(gone_lines())
                        # Minuteur de lune de sang de la session : le plus avance des joueurs
                        # en ligne. Il voyage dans le TIME redistribue ; le joueur qui mene
                        # l'heure ne recoit pas de TIME, donc on lui renvoie le sien quand un
                        # autre joueur a un minuteur plus avance.
                        moons = [c.moon for c in clients.values() if c.moon is not None]
                        # Wie nog geen bloedmaan had na die van een ander, telt niet mee : zijn hoge timer zou
                        # daar meteen een tweede bloedmaan geven. Niemand over : -1, de plugin neemt niets over.
                        session_moon = max((c.moon for c in clients.values()
                                            if c.moon is not None and not world_of(c).moon_old), default=-1.0) if moons else None
                        if had_moon and last_time and len(last_time.split()) > 3:
                            fields = last_time.split()
                            fields[3] = f"{session_moon:.1f}"
                            last_time = " ".join(fields)
                            dirty = True
                        if session_moon is not None:
                            payload = f"{parts[1]} {parts[2]} {parts[3]} {session_moon:.1f}"
                        if session_abs is not None and absolute <= session_abs:
                            # En retard sur l'heure, mais sa meteo compte s'il est le joueur de
                            # reference : les autres la recoivent avec l'heure de la session.
                            players = [c for c in clients.values() if not c.pilot and c.weather is not None]
                            if last_time and players and client is min(players, key=lambda c: c.pid):
                                for other in list(clients.values()):
                                    if other is not client and not other.pilot:
                                        send(other, time_for(other, last_time))
                            continue
                        session_abs = absolute
                        if clock_owner is not client:
                            clock_owner = client
                            # Deux joueurs a la meme heure se relaient sans cesse : on n'en journalise qu'une partie.
                            owner_changes += 1
                            if owner_changes <= 5 or owner_changes % 200 == 0:
                                log(f"joueur {client.pid} : fait avancer l'heure de la session (TIME {payload}), changement n.{owner_changes}")
                        last_time = payload
                        dirty = True
                        if client.times == 1 or client.times % 60 == 0:
                            log(f"joueur {client.pid} : monde n.{client.times} = TIME {payload}")
                        for other in list(clients.values()):
                            if other is not client:
                                send(other, time_for(other, payload))
                        if session_moon is not None and client.moon is not None and session_moon > client.moon + 3.0:
                            send(client, time_for(client, payload))
                        continue
                    elif parts[0] == "EMTX":
                        client.emtx = getattr(client, "emtx", 0) + 1
                        if client.emtx == 1 or client.emtx % 200 == 0:
                            log(f"joueur {client.pid} : position d'ennemi n.{client.emtx} = {parts[1]} a {parts[2]} m de lui")
                        enemy = (float(parts[6]), float(parts[10]), float(parts[14]))
                        lease_report(client, int(parts[1], 16), float(parts[2]), time.monotonic(),
                                     enemy if all(abs(v) < 100000.0 for v in enemy) else None)
                    elif parts[0] == "EDST":
                        lease_report(client, int(parts[1], 16), float(parts[2]), time.monotonic())
                    elif parts[0] == "DEMO":
                        log(f"joueur {client.pid} : cinematique {payload}")
                    elif parts[0] == "TALK":
                        log(f"joueur {client.pid} : conversation {payload}")
                    elif parts[0] == "DROT":
                        beast = int(parts[1], 16)
                        if not client.pilot and (beast in beast_angles or len(beast_angles) < MAX_BEAST_ANGLES):
                            beast_angles[beast] = (client.pid, payload)
                            beast_angles.pop(BEAST_TWINS.get(beast), None)
                        client.drot = getattr(client, "drot", 0) + 1
                        if client.drot <= 20 or client.drot % 100 == 0:
                            log(f"joueur {client.pid} : inclinaison de Creature divine n.{client.drot} = {payload}")
                    elif parts[0] == "EAS":
                        lease_mood(client, int(parts[1], 16), parts[2], time.monotonic())
                        lease_animation(client, int(parts[1], 16), parts[2], int(parts[3]) if len(parts) > 3 else 0, time.monotonic())
                        client.eas = getattr(client, "eas", 0) + 1
                        if client.eas <= 20 or client.eas % 200 == 0:
                            log(f"joueur {client.pid} : animation d'ennemi n.{client.eas} = {payload}")
                    elif parts[0] == "GEAR":
                        if getattr(client, "gear", None) != payload:
                            client.gear = payload
                            log(f"joueur {client.pid} : armure {payload}")
                    elif parts[0] == "WPN":
                        slot = int(parts[1])
                        if not 0 <= slot < WPN_SLOTS:
                            continue
                        wpn = getattr(client, "wpn", {})
                        client.wpn = wpn
                        if wpn.get(slot) != parts[2]:
                            wpn[slot] = parts[2]
                            log(f"joueur {client.pid} : objet porte {parts[1]} = {parts[2]} (position {parts[6]} {parts[10]} {parts[14]})")
                    elif parts[0] == "BOMB":
                        # Emplacement borne (0 ronde, 1 cube) : sinon un client pouvait remplir sans fin le
                        # dictionnaire ci-dessous (relecture Codex).
                        slot = int(parts[1])
                        if not 0 <= slot < BOMB_SLOTS or parts[16] not in ("0", "1"):
                            continue
                        bombs = getattr(client, "bombs", {})
                        client.bombs = bombs
                        if bombs.get(slot) != (parts[2], parts[3]):
                            bombs[slot] = (parts[2], parts[3])
                            log(f"joueur {client.pid} : bombe {slot} = type {parts[2]} n.{parts[3]} (position {parts[7]} {parts[11]} {parts[15]})")
                    elif parts[0] == "ODEL":
                        thing = int(parts[1], 16)
                        if thing <= 0 or parts[2:] not in ([], ["1"]):
                            continue
                        if parts[2:] and not client.pilot:
                            now = time.monotonic()
                            if in_scene(client, client.scene, now):
                                remember_gone(broken, thing, client.scene)
                                note_gone(client, thing)
                        client.odel = getattr(client, "odel", 0) + 1
                        if client.odel <= 40 or client.odel % 200 == 0:
                            log(f"joueur {client.pid} : objet detruit n.{client.odel} = {payload}")
                    elif parts[0] == "TREE":
                        tree = int(parts[1], 16)
                        if tree <= 0 or any(abs(float(v)) > MAX_FALL_DIRECTION for v in parts[2:5]):
                            continue
                        if not client.pilot:
                            if tree not in felled:
                                no_trunk.discard(tree)
                            remember_gone(felled, tree, payload)
                            note_gone(client, tree)
                        client.trees = getattr(client, "trees", 0) + 1
                        if client.trees <= 40 or client.trees % 200 == 0:
                            log(f"joueur {client.pid} : omgehakte boom n.{client.trees} = {payload}")
                    elif parts[0] == "TRNK":
                        tree = int(parts[1], 16)
                        if tree <= 0:
                            continue
                        if not client.pilot and tree in felled:
                            no_trunk.intersection_update(felled)
                            no_trunk.add(tree)
                            dirty = True
                    elif parts[0] in ("TRCH", "TROF"):
                        fire = int(parts[1], 16)
                        if fire <= 0 or parts[2:] not in ([], ["1"]):
                            continue
                        if parts[0] == "TROF":
                            fires.pop(fire, None)
                        elif parts[2:] and not client.pilot:
                            remember(fires, MAX_FIRES, fire, payload, FIRE_LIFETIME)
                        client.trch = getattr(client, "trch", 0) + 1
                        if client.trch <= 40 or client.trch % 200 == 0:
                            state = "allumee" if parts[0] == "TRCH" else "eteinte"
                            log(f"joueur {client.pid} : torche {state} n.{client.trch} = {payload}")
                    elif parts[0] in ("MPIN", "MSTP"):
                        a, b = int(parts[1]), int(parts[2])
                        if parts[0] == "MPIN":
                            if not (0 <= a <= 4 and b in (0, 1) and parts[6] in ("0", "1")):
                                continue
                        elif not (a in (0, 1) and 27 <= b <= 36):
                            continue
                        if any(abs(float(v)) > 20000 for v in parts[3:6]):
                            continue
                        client.mapshare = getattr(client, "mapshare", 0) + 1
                        if client.mapshare <= 40 or client.mapshare % 200 == 0:
                            log(f"joueur {client.pid} : carte partagee n.{client.mapshare} = {payload}")
                    elif parts[0] == "PVP":
                        if not (parts[1] in ("1", "2", "3", "4") and 1 <= int(parts[2]) <= 400):
                            continue
                        if parts[1] != "4" and not args.friendly_fire:
                            # Een oudere mod kent RULE FF niet en stuurt zijn treffers toch.
                            client.pvp_off = getattr(client, "pvp_off", 0) + 1
                            if client.pvp_off <= 10 or client.pvp_off % 200 == 0:
                                log(f"joueur {client.pid} : treffer niet doorgegeven, elkaar raken staat uit n.{client.pvp_off} = {payload}")
                            continue
                        client.pvp = getattr(client, "pvp", 0) + 1
                        if client.pvp <= 40 or client.pvp % 200 == 0:
                            log(f"joueur {client.pid} : raakt de partner n.{client.pvp} = {payload}")
                    elif parts[0] == "TPH":
                        side, state, ms = (int(p) for p in parts[1:4])
                        if not (0 <= side <= 2 and 0 <= state <= 3 and 0 <= ms <= 600000):
                            continue
                        what = ("vasthouden begonnen", "vasthouden te kort", "lang genoeg vastgehouden", "vraag in beeld")[state]
                        log(f"joueur {client.pid} : teleport, {('', 'linker stick ', 'rechter stick ')[side]}{what} ({ms} ms)")
                    elif parts[0] == "TPQ":
                        if parts[1] not in ("1", "2"):
                            continue
                        now = time.monotonic()
                        last_kind, last_at = getattr(client, "tpq_last", (None, 0.0))
                        if last_kind == (parts[1], target) and now - last_at < TPQ_REPEAT_S:
                            log(f"joueur {client.pid} : zelfde teleportverzoek opnieuw binnen {TPQ_REPEAT_S:g} s, niet doorgegeven")
                            continue
                        client.tpq_last = ((parts[1], target), now)
                        log(f"joueur {client.pid} : teleportverzoek {'tpa' if parts[1] == '1' else 'tpahere'}")
                    elif parts[0] == "TPR":
                        if parts[1] not in ("0", "1"):
                            continue
                        log(f"joueur {client.pid} : antwoord op teleportverzoek {'ja' if parts[1] == '1' else 'nee'}")
                        # Beantwoord of ingetrokken : dezelfde vraag meteen nog eens is echt een nieuwe vraag.
                        for c in clients.values():
                            c.tpq_last = (None, 0.0)
                    elif parts[0] == "GIVE":
                        # Alleen cijfers : int() zou ook "1_0" of "+5" aannemen.
                        # Eigen namen : "flags" en dergelijke zijn hier al de staat van de relay.
                        give_serial, give_kind, give_item, give_count, give_dur, give_bits, give_bonus = parts[1:8]
                        if not (give_serial.isdigit() and 0 < int(give_serial) < 2**31 and give_kind in GIVE_TYPES
                                and give_count.isdigit() and 1 <= int(give_count) <= 999
                                and give_dur.isdigit() and int(give_dur) <= 1000000):
                            continue
                        if give_kind in GIVE_EQUIPMENT:
                            if give_count != "1" or int(give_dur) <= 0:
                                continue
                        elif give_kind in GIVE_ARMOR:
                            if (give_count != "1" or int(give_dur) > 15 or not give_item.startswith("Armor_")
                                    or int(give_bits, 16) != 0 or int(give_bonus) != 0):
                                continue
                        elif give_dur != "0" or int(give_bits, 16) != 0 or int(give_bonus) != 0:
                            continue
                        log(f"joueur {client.pid} : geeft {give_count} x {give_item} (aanbod {give_serial})")
                        if client.mail_key is not None:
                            gift_offer(client, int(give_serial), " ".join(parts[2:8]))
                    elif parts[0] == "GIVK":
                        cook = [int(v) for v in parts[2:7]]
                        if not (parts[1].isdigit() and 0 < int(parts[1]) < 2**31
                                and all((-1 if i == 3 else 0) <= v <= top for i, (v, top) in enumerate(zip(cook, GIVE_COOK_MAX)))):
                            continue
                        client.give_cook = (int(parts[1]), " ".join(parts[2:]))
                    elif parts[0] in ("GIVR", "GIVD"):
                        give_first, give_second, give_answer = parts[1:4]
                        if not (give_first.isdigit() and give_second.isdigit() and give_answer in ("0", "1")
                                and int(give_first) < 2**31 and int(give_second) < 2**31):
                            continue
                        if parts[0] == "GIVR" and (int(give_first) <= 0 or int(give_second) <= 0):
                            continue
                        if parts[0] == "GIVD" and int(give_first) <= 0:
                            continue
                        log(f"joueur {client.pid} : {'antwoord' if parts[0] == 'GIVR' else 'besluit'} geven {payload}")
                        if parts[0] == "GIVR":
                            gift_answer(client, int(give_first), int(give_second), give_answer == "1")
                        elif client.mail_key is not None:
                            gift_offers.pop((client.mail_key, int(give_first)), None)   # vervallen, of op de oude manier gegeven
                    elif parts[0] == "ARMR":
                        if not parts[1].startswith("Armor_"):
                            continue
                        client.armr = getattr(client, "armr", 0) + 1
                        if client.armr <= 40 or client.armr % 200 == 0:
                            log(f"joueur {client.pid} : kleding gedeeld n.{client.armr} = {payload}")
                        share_item(client, "ARMR", parts[1])
                    elif parts[0] == "KITM":
                        if not parts[1].startswith("Obj_"):
                            continue
                        log(f"joueur {client.pid} : sleutelvoorwerp gedeeld = {payload}")
                        share_item(client, "KITM", parts[1])
                    elif parts[0] == "QRWD":
                        if not add_quest_reward(rescue_key(client), payload):
                            continue
                        log(f"joueur {client.pid} : questbeloning gedeeld = {payload}")
                    elif parts[0] == "KAGO":
                        if parts[1] not in ("1", "2", "3", "4", "5", "6"):
                            continue
                    elif parts[0] == "SWAI":
                        # Version en chiffres seulement : int() accepterait « 1_0 », que le plugin lirait 1 (relecture Codex).
                        if (parts[2] not in ("0", "1") or int(parts[1], 16) <= 0 or not parts[3].isdigit()
                                or not 0 < int(parts[3]) < 2**31):
                            continue
                        client.swai = getattr(client, "swai", 0) + 1
                        if client.swai <= 40 or client.swai % 200 == 0:
                            log(f"joueur {client.pid} : interrupteur IA n.{client.swai} = {payload}")
                    elif parts[0] == "SWST":
                        if parts[2] not in ("0", "1"):
                            continue
                        client.swst = getattr(client, "swst", 0) + 1
                        if client.swst <= 40 or client.swst % 200 == 0:
                            log(f"joueur {client.pid} : interrupteur n.{client.swst} = {payload}")
                    elif parts[0] == "HROT":
                        if not (0 < int(parts[1], 16) <= 0xffffffff and abs(float(parts[2])) <= math.pi + 0.00001
                                and abs(float(parts[3])) <= 8.0):
                            continue
                    elif parts[0] == "ICEX":
                        owner, slot, serial = map(int, parts[1:4])
                        if (not 0 < owner <= 0x7fffffff or owner == client.pid or not 0 <= slot < ICE_SLOTS
                                or not 0 < serial <= 0xffffffff):
                            continue
                    elif parts[0] == "ICE":
                        if not 0 <= int(parts[1]) < ICE_SLOTS or parts[3] not in ("0", "1"):
                            continue
                        ices = getattr(client, "ices", {})
                        client.ices = ices
                        if ices.get(int(parts[1])) != (parts[2], parts[3]):
                            ices[int(parts[1])] = (parts[2], parts[3])
                            log(f"joueur {client.pid} : pilier de glace {parts[1]} = n.{parts[2]} present {parts[3]} (position {parts[7]} {parts[11]} {parts[15]})")
                    elif parts[0] == "RUNE":
                        kind, hashed, now = int(parts[1]), int(parts[2], 16), time.monotonic()
                        if (kind not in (0, 1, 2, 3) or hashed == 0 or not 0 <= int(parts[3]) <= 0xffffffff
                                or not valid_parked(parts[4:16]) or not in_scene(client, parts[16], now)):
                            continue
                        key = (parts[16], hashed)
                        before = rune_owners.get(key)
                        if not rune_allowed(rune_owners, key, client.pid, kind, now):
                            if getattr(client, "rune_refused", None) != key:
                                client.rune_refused = key
                                log(f"joueur {client.pid} : rune op {hashed:08x} geweigerd, het voorwerp is van een andere speler")
                            continue
                        client.rune_refused = None
                        if before is None or before[:2] != (client.pid, kind):
                            log(f"joueur {client.pid} : rune {kind} op {hashed:08x} (plek {parts[7]} {parts[11]} {parts[15]})")
                    elif parts[0] == "ARRW":
                        now = time.monotonic()
                        if not in_scene(client, parts[10], now):
                            continue
                        if not hasattr(client, "arrows"):
                            client.arrows, client.arrow_hits = {}, 0
                        phase, kind, number = map(int, parts[1:4])
                        if not arrow_allowed(client.arrows, phase, kind, number, [float(v) for v in parts[4:7]],
                                             [float(v) for v in parts[7:10]], now):
                            continue
                        if phase == 2:
                            client.arrow_hits += 1
                            if client.arrow_hits <= 40 or client.arrow_hits % 50 == 0:
                                log(f"joueur {client.pid} : pijl n.{client.arrow_hits} soort {kind} ingeslagen op {parts[4]} {parts[5]} {parts[6]}")
                    elif parts[0] == "RIMP":
                        if (int(parts[1], 16) == 0 or any(abs(float(v)) > 1e6 for v in parts[2:5])
                                or any(abs(float(v)) > PARKED_POS for v in parts[5:8]) or not -1 <= int(parts[11]) < 256):
                            continue
                    elif parts[0] == "VPRK":
                        if parts[1] not in ("0", "1") or not valid_parked(parts[2:14]):
                            continue
                        if getattr(client, "parked_bike", "0") != parts[1]:
                            client.parked_bike = parts[1]
                            log(f"joueur {client.pid} : geparkeerde motor {parts[1]} (plek {parts[5]} {parts[9]} {parts[13]})")
                    elif parts[0] == "CAMP":
                        slot, serial, state = map(int, parts[1:4])
                        if (not 0 <= slot < CAMP_SLOTS or not 0 < serial <= 0xffffffff or state not in (0, 1, 2)
                                or any(abs(float(v)) > PARKED_POS for v in parts[4:7])):
                            continue
                        camps = getattr(client, "camps", {})
                        client.camps = camps
                        if camps.get(slot) != (serial, state):
                            camps[slot] = (serial, state)
                            log(f"joueur {client.pid} : kampvuur {payload}")
                    elif parts[0] == "HPRK":
                        if (not all(0 <= int(v, 16) < n for v, n in zip(parts[1:6], HORSE_LOOK))
                                or not valid_parked(parts[6:18])):
                            continue
                        body = int(parts[1], 16)
                        if getattr(client, "parked_horse", 0) != body:
                            client.parked_horse = body
                            client.parked_horse_at = None
                            log(f"joueur {client.pid} : achtergelaten paard, lijf {body} (plek {parts[9]} {parts[13]} {parts[17]})")
                        # Loopt het (gefloten, geschrokken), dan ook in het logboek ; hoogstens een keer per 5 s.
                        spot, now, old = [float(parts[i]) for i in (9, 13, 17)], time.monotonic(), getattr(client, "parked_horse_at", None)
                        if old is None:
                            client.parked_horse_at = (spot, now)
                        elif now - old[1] >= 5 and math.dist(spot, old[0]) > 5:
                            client.parked_horse_at = (spot, now)
                            log(f"joueur {client.pid} : achtergelaten paard loopt, nu op {parts[9]} {parts[13]} {parts[17]}")
                    elif parts[0] in ("GRAS", "BRND") and not grass_allowed(client.grass, parts[0], time.monotonic()):
                        continue
                    elif parts[0] == "GRAS":
                        if (int(parts[1]) not in GRASS_KINDS or not 0 <= int(parts[2]) <= 15 or any(abs(float(v)) >= 20000 for v in parts[3:6])
                                or not 0 < float(parts[6]) <= 60 or not 0 < float(parts[7]) <= 100):
                            continue
                        client.cuts = getattr(client, "cuts", 0) + 1
                        if client.cuts <= 20 or client.cuts % 100 == 0:
                            log(f"joueur {client.pid} : gras gemaaid n.{client.cuts} = {payload}")
                    elif parts[0] == "BRND":
                        if abs(int(parts[1])) > 2000 or abs(int(parts[2])) > 2000:
                            continue
                        client.burns = getattr(client, "burns", 0) + 1
                        if client.burns <= 20 or client.burns % 100 == 0:
                            log(f"joueur {client.pid} : gras in brand n.{client.burns} = {payload}")
                    elif parts[0] == "FIRE":
                        if not 0 <= int(parts[1]) < FIRE_KINDS:
                            continue
                        client.fires = getattr(client, "fires", 0) + 1
                        if client.fires <= 20 or client.fires % 100 == 0:
                            log(f"joueur {client.pid} : depart de feu n.{client.fires} = {payload}")
                    elif parts[0] == "EHAS":
                        now = time.monotonic()
                        if not valid_presence(parts[1:]) or not in_scene(client, parts[-1], now):
                            continue
                        client.ehas = getattr(client, "ehas", 0) + 1
                        gone = (lives.get((parts[-1], int(parts[1], 16))) == 0 and parts[-1] == "MainField"
                                and not any(part in parts[2] for part in RISING))
                        if client.ehas <= 100 or client.ehas % 100 == 0:
                            log(f"joueur {client.pid} : vijand n.{client.ehas} = {' '.join(parts[1:5])}{', maar die is al verslagen' if gone else ''}")
                        if gone:
                            send(client, f"LIFE 0 {parts[1]} 0 {parts[-1]}\n", state_scene=parts[-1])
                            continue
                    elif parts[0] == "EARM":
                        if not valid_gear(client.pid, parts[1:]):
                            continue
                    elif parts[0] == "ESPN":
                        if not valid_spawn(client.pid, parts[1:]):
                            continue
                        if parts[3] != "1":
                            # Weg of verslagen : zijn leven niet meer teruggeven bij STATE.
                            lives.pop((parts[-1], int(parts[1], 16)), None)
                            leases.pop((parts[-1], int(parts[1], 16)), None)
                        client.espn = getattr(client, "espn", 0) + 1
                        if parts[3] != "1" or client.espn <= 20 or client.espn % 200 == 0:
                            log(f"joueur {client.pid} : vijand zonder kaartnummer n.{client.espn} = {' '.join(parts[1:5])}")
                    elif parts[0] == "SAVED":
                        log(f"joueur {client.pid} : releve par son partenaire ({payload} m)")
                        players = [c for c in clients.values() if not c.pilot and entered(c)]
                        rescuer = target or next((c for c in players if c is not client), None)
                        if rescuer is not None and not client.pilot:
                            rescues[rescue_key(rescuer)] = time.time() + RESCUE_DELAY
                            dirty = True
                            log(f"redding : speler {rescuer.pid} redde speler {client.pid}, kan over {RESCUE_DELAY:.0f} s weer redden")
                            for c in players:
                                tell_rescue(c, rescuer)
                    elif parts[0] == "GIFT":
                        log(f"joueur {client.pid} : don {payload}")
                    elif parts[0] == "MEAL":
                        log(f"joueur {client.pid} : repas partage, {payload} quarts")
                    elif parts[0] == "HP":
                        client.dead = int(parts[1]) <= 0
                        lease_watch(time.monotonic())
                    elif parts[0] == "LIFE":
                        # Derniere vie annoncee par ennemi, pour un joueur qui arrive plus tard.
                        # Memoire vive seulement (pas sur disque) : au redemarrage du serveur,
                        # les ennemis entames sont oublies.
                        if not in_scene(client, client.scene, time.monotonic()):
                            continue
                        enemy = int(parts[1], 16)
                        if enemy not in LIVE_BOSS_LIFE:
                            key = (client.scene, enemy)
                            if key not in lives and full(lives, MAX_LIVES, "lives"):
                                continue
                            lives[key] = int(parts[2])
                            full(lives, MAX_LIVES, "lives")
                        lease_hit(client, enemy, time.monotonic())
                        client.lifes = getattr(client, "lifes", 0) + 1
                        if client.lifes <= 20 or client.lifes % 100 == 0:
                            log(f"joueur {client.pid} : vie d'ennemi n.{client.lifes} = {payload}")
                    else:
                        if parts[0] == "MTX":
                            pos = tuple(float(parts[i]) for i in (4, 8, 12))
                            if all(abs(v) < 100000.0 for v in pos):
                                now = time.monotonic()
                                scene = parts[-1]
                                if not in_scene(client, scene, now):
                                    if client.scene is not None:
                                        encounter_leave(client, now)
                                    client.scene_since = now
                                client.pos, client.scene, client.scene_at = pos, scene, now
                        client.count += 1
                        client.last = payload
                        if client.count == 1 or client.count % 100 == 0:
                            log(f"joueur {client.pid} : etat n.{client.count} = {parts[0]} {payload}")
                    if parts[0] in SCENE_EFFECTS or parts[0] in POSE_SCOPED:
                        # Les effets portent leur carte. Les autres messages
                        # spatiaux utilisent la derniere pose dans le protocole actuel.
                        scene = parts[-1] if parts[0] in SCENE_EFFECTS else client.scene
                        now = time.monotonic()
                        if not in_scene(client, scene, now):
                            continue
                        relayed = payload
                        if parts[0] == "GDRP":
                            # Bonus absents remplacés par des zéros, puis carte reconnue par le relais.
                            # Les clients v7 plus anciens lisent les champs précédents.
                            bonus_padding = " 0" * (9 - len(parts))
                            relayed = f"{payload}{bonus_padding} {scene}"
                        elif parts[0] == "EAS" and len(parts) == 3:
                            relayed = f"{payload} 0 {scene}"
                        elif parts[0] in ("LIFE", "EMTX", "EDST", "EAS", "SWAI"):
                            relayed = f"{payload} {scene}"
                        for other in list(clients.values()):
                            if parts[0] == "ICEX" and not other.pilot and other.pid != owner:
                                continue
                            if other is not client and (other.pilot or in_scene(other, scene, now)):
                                send(other, f"{parts[0]} {client.pid} {relayed}\n", scene_source=None if other.pilot else client)
                    else:
                        for other in list(clients.values()):
                            if parts[0] in ("ARMR", "KITM") and other.mail_key is not None:
                                continue   # kreeg het al als post
                            if parts[0] == "FLAG" and withheld(other, h):
                                continue   # moet zelf nog opnieuw beginnen ; krijgt hem daarna bij zijn STATE
                            if other is not client and (target is None or other is target):
                                send(other, f"{parts[0]} {client.pid} {payload}\n")
                else:
                    # Begrensd : een oude plugin of kwaadwillende client mag het logbestand niet volschrijven.
                    client.ignored_lines = getattr(client, "ignored_lines", 0) + 1
                    if client.ignored_lines <= 50:
                        log(f"joueur {client.pid} : ligne ignoree {raw[:80]!r}")
            gifts_tell()

    # Laatste kans : een bezet bestand (virusscanner, back-up) even afwachten. De launcher wacht 3 s op ons.
    for _ in range(10):
        save_state()
        if not args.state or not dirty:
            break
        time.sleep(0.15)
    if ledger is not None:
        ledger.ledger.close()
    if args.state and dirty:
        log("laatste voortgang niet opgeslagen")
        return 1


if __name__ == "__main__":
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        pass
