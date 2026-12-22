# BotW Switch Co-op

Online two-player co-op for *The Legend of Zelda: Breath of the Wild* **1.9.0** (Switch version), played on the
**Ryujinx** emulator. You and a friend play in the same Hyrule: you see each other, progress is shared, and you can
fight side by side (or against each other).

This is a fork of [dorianskyfr/BOTW-COOP-mod](https://github.com/dorianskyfr/BOTW-COOP-mod). The mod itself (a
`subsdk9` plugin) comes from there; this fork adds a one-click **launcher in English and Dutch**, automatic updates
and a number of extra co-op features.

> **No game files are included.** Everything the mod needs from the game is generated on your own PC, from your own
> copy of the game, when you install it.

## Contents

- [Features](#features)
- [Requirements](#requirements)
- [Installing](#installing)
- [Playing](#playing)
- [Controls](#controls)
- [Updates](#updates)
- [Troubleshooting and FAQ](#troubleshooting-and-faq)
- [Building from source](#building-from-source)
- [Credits](#credits)
- [License and legal](#license-and-legal)

## Features

**Playing together**

- Your friend appears in your world as a moving, animated **Link with their own gear**: armour (dyed too), weapons,
  shield and bow. Hit, fall, death and get-up animations are mirrored.
- **Horse, motorcycle and paraglider**: you see your friend ride and glide, and a parked Master Cycle stays where they
  left it. You can only use your own motorcycle and your own bombs.
- **Shared world**: time of day, Blood Moon, weather, and progress (shrines, towers, Divine Beasts, Korok seeds).
  Picked-up items and defeated enemies disappear for both of you; enemies have the same health, position and
  animations on both screens.
- **Loot**: tough enemies (silver and gold ones, Lynels, Hinoxes, Taluses and Moldugas) drop loot for both of you when
  you are both nearby. Normal enemies drop it once.
- **Enemy aggro**: an enemy picks one of you as its target, and one that is only angry at your friend does not hurt
  you.
- **Shared rewards**: when your friend finishes a shrine you also get the Spirit Orb; when they free a Divine Beast
  you also get the Champion's ability.
- **Go in together**: when your friend enters a shrine or Divine Beast you get a prompt to follow them.
- **Shared cutscenes**, shared meals (healing) and **revive**: if you die near your partner, they can bring you back.
- Each player keeps their own inventory, health and equipment. Chests are opened per player.

**Map and partner**

- **Shared map**: stamps and the five coloured pins appear on both maps and minimaps, and removing them works for
  both.
- **Partner marker**: your friend shows as an orange arrow on the map and minimap.
- Optional in-game partner info: their name and online status in the pause menu, distance and direction near the
  minimap, and a health bar above their head.
- Optional **partner panel**: a small window on top of the game with your friend's distance, direction and hearts.

**Teleport and travel**

- **Teleport to your partner** by holding the left stick for 1.5 seconds. Up to 250 m you land next to them; further
  away you jump there directly, or travel to a nearby shrine or tower first and continue by yourself. If it cannot
  happen right now (loading, cutscene, friend in mid-air) the request waits.
- Optional "ask first" mode: your friend has to say yes before you teleport.

**Combat between players (optional)**

- With "Players can hit each other" on, swords, extra attacks (spin attack, flurry rush, jump and horseback attacks),
  arrows and bombs hurt your friend, with proper hit reactions.
- **Shield block**: hold ZL with a shield equipped to block hits from the front.

**Items**

- **Give items** to each other (hold L + R): the other player accepts or declines, and declined items can be taken
  back.
- Optional **shared wallet**: one rupee balance for both players.
- Optional: new clothing found by one player is given to the other too.

**Experimental** (each has its own checkbox in the launcher; new and not yet tested in real play)

- Falling trees, campfires you make, rafts, long-distance teleport, and night enemies and Yiga (off by default).

**Launcher**

- One window in **English or Dutch** (switch with **EN | NL** at the bottom).
- Builds and installs the mod from your own game files with one click, and downloads a portable Python for that by
  itself.
- **Host or join** with a password; the host's address is masked on screen (safe for streaming).
- **Profile check**: the game only starts on a dedicated Ryujinx co-op profile, so your own saves are never touched.
  The mod also plays on a separate `coop` copy of the save data.
- **Automatic updates** from this repository's GitHub releases (it always asks first).
- Optional **Infinite Durability** patch, a **Performance** window for Zelda-only Ryujinx settings, a **Controls**
  overview, two players on one PC, a "Previous version" button and a "Logs to send" button for bug reports.
- Offers a newer Ryujinx version when one is found, but never switches by itself.

## Requirements

Both players need:

- **Windows** 10 or 11 (64-bit).
- **[Ryujinx](https://git.ryujinx.app/)**, set up with your own keys (`prod.keys`) and firmware. Eden also works.
- Your own, legally dumped copy of **Breath of the Wild** (`.nsp` or `.xci`) and the **1.9.0 update** (`.nsp`).
- For online play: a **private VPN** that both of you join, such as
  [Radmin VPN](https://www.radmin-vpn.com/), [ZeroTier](https://www.zerotier.com/) or
  [Tailscale](https://tailscale.com/). (On the same home network you don't need one.)
- An internet connection the first time, to download Python and its packages.

Both players must use **exactly the same version** of the launcher and mod.

## Installing

1. Go to the [Releases](https://github.com/wesssaa/botw-switch-coop/releases) page and download
   `BotwCoopLauncher.exe` and `botw-coop-mod-nl.zip` from the latest release.
2. Put both files **in the same folder**. Do not unzip the zip.
3. Start Ryujinx once and make sure the game runs. Then close Ryujinx.
4. Start `BotwCoopLauncher.exe` and open **Settings**:
   - choose `Ryujinx.exe`, your base game file and the 1.9.0 update;
   - pick a **Ryujinx profile for co-op**, or create one with **+ Create new profile…**;
   - enter your name (your friend sees it in messages).
5. Click **Save**, then **Install / update**. The launcher reads the files it needs from your game (read only), generates the mod files and
   installs the mod into Ryujinx. The first time this takes a few minutes.

## Playing

1. Both: start your VPN (for online play).
2. **Host**: open the launcher, choose **I'm hosting**, optionally set a game password, and click **Play**. The
   launcher shows the address your friend needs (click **Copy** to share it without showing it).
3. **Friend**: choose **I'm joining a friend**, paste the host's address (something like `a.b.c.d`), enter the same
   password and click **Play**.
4. Load a save or start a new game on the co-op profile. You will see "Coop: connected", and a few seconds later
   you see each other.

The game server runs on the host's PC (TCP port 47800). The first time, Windows may ask whether Python may use the
network: allow it on **private networks**.

## Controls

| Button | Co-op action |
| --- | --- |
| Hold left stick 1.5 s | Teleport to your friend, or say yes to a request |
| Hold right stick 1.5 s | Ask your friend to come to you, or say no |
| ZL (with shield) | Block a hit from your friend |
| L + R, then Y | Give the selected item; A accept, B decline, X take back |
| L + R + D-pad | Choose item and amount to give |

The launcher's **Controls…** window shows the full overview.

## Updates

When the launcher starts, it checks the latest release of this repository. If there is a newer version, it asks
whether to download it. If you say yes:

- the mod zip next to the launcher is replaced (the old one is kept as `.oud`);
- if the launcher itself is newer, `BotwCoopLauncher.exe` is replaced too and the launcher restarts.

Downloads only come from this repository's releases and are checked with the SHA-256 hashes in `update.json`, which
must also match the digests GitHub publishes. No
personal data is sent. If you are offline, nothing happens. Remember that **both players need the same version**, so
update together.

## Troubleshooting and FAQ

**"Coop: version mismatch"**
You and your friend have different versions. Both update to the latest release.

**The friend cannot connect**
Check that both of you are on the same VPN network and that the VPN is running, that the address and password match,
and that the host's Windows Firewall allows Python on private networks. The launcher's **Test** button checks the
connection.

**The game will not start: "wrong profile"**
Pick a co-op profile in Settings (or create one) and close Ryujinx before you click Play. This check protects your
own saves.

**The game crashes at start with version 1.9.0**
Turn on **Ignore Missing Services** in Ryujinx. The launcher has a checkbox that does this for you.

**Keys not found**
Start Ryujinx once with your own `prod.keys` installed, then try again.

**Will this touch my normal saves?**
No. The mod plays on its own `coop` copy of the save data, and the launcher only starts the game on the co-op profile
you chose.

**How do I report a problem?**
Click **Logs to send**: it puts an archive with the logs on your desktop (without your password). Open an issue and
attach it. Check it first if you are worried about what is in it.

**Can I uninstall it?**
Yes: **Uninstall** in the launcher removes the mod from Ryujinx.

## Building from source

- **Plugin** (`plugin/`): needs MSYS2 with devkitPro (devkitA64). exlaunch is included in `third_party/exlaunch`.
  From an MSYS2 shell: `bash plugin/build.sh "<project folder>"`; the result is `build/deploy/subsdk9`.
- **Launcher** (`tools/launcher/`): .NET 10 SDK, then
  `dotnet publish tools/launcher/BotwCoopLauncher.csproj -c Release`.
- **Generator scripts** (`tools/build_*.py`, `gamedata_names.py`, `audit_quest_objects.py`): Python 3 with `oead`
  and `rstb`. The launcher runs them on the player's PC.
- **Relay server** (`tools/relay.py`): `python tools/relay.py --host <address> --password <password>`. Tests:
  `python tools/test_relay.py`. `tools/testmaat.py` is a fake second player for testing with one game instance.
- **Release**: `tools/make-release.ps1` builds the mod zip and launcher; `tools/make-release-nl.ps1` prepares
  `update.json` and (with `-Publish`) the GitHub release.

The plugin, relay and launcher share one network protocol: always update them together. Most code comments are in
French or Dutch.

## Credits

- **[dorianskyfr](https://github.com/dorianskyfr/BOTW-COOP-mod)**: original BOTW-COOP-mod, on which this fork is
  based.
- **[exlaunch](https://github.com/shadowninja108/exlaunch)** by shadowninja108: the code injection framework the
  plugin is built on.
- **[oead](https://github.com/zeldamods/oead)** and **[rstb](https://github.com/zeldamods/rstb)** from the
  zeldamods community, used to read and build game formats.
- **[LibHac](https://github.com/Thealexbarney/LibHac)** (Ryujinx.LibHac), used by the launcher to read your game
  files.
- The Ryujinx team, and everyone documenting BotW's internals.

## License and legal

The code is released under the MIT License ([LICENSE](LICENSE)). Exceptions are listed in [NOTICE](NOTICE):
exlaunch (`third_party/exlaunch`) is GPL-2.0, and so are compiled plugin binaries (`subsdk9`).

This repository contains **no game files, assets or keys**. You need your own legally obtained copy of the game. *The
Legend of Zelda: Breath of the Wild* is a trademark of Nintendo. This project is not affiliated with or endorsed by
Nintendo.
