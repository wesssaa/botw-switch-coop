# BotW Switch Co-op: online multiplayer for Zelda: Breath of the Wild (Switch version, Ryujinx)

[![Status: early development](https://img.shields.io/badge/status-early%20development-orange)](#early-development)
[![Latest release](https://img.shields.io/github/v/release/wesssaa/botw-switch-coop?label=latest%20release)](https://github.com/wesssaa/botw-switch-coop/releases/latest)
[![Launcher downloads](https://img.shields.io/github/downloads/wesssaa/botw-switch-coop/BotwCoopLauncher.exe?label=launcher%20downloads)](https://github.com/wesssaa/botw-switch-coop/releases)
[![Game version 1.9.0](https://img.shields.io/badge/game%20version-1.9.0-blue)](#what-you-need)
[![Platform: Windows, Ryujinx](https://img.shields.io/badge/platform-Windows%20%7C%20Ryujinx-informational)](#what-you-need)
[![License](https://img.shields.io/github/license/wesssaa/botw-switch-coop)](#license-and-legal)

![BotW Switch Co-op: play Breath of the Wild online with a friend](docs/images/banner.jpg)

Play *The Legend of Zelda: Breath of the Wild* online with a friend. This free fan-made mod adds **two-player online
co-op** to the **Nintendo Switch version (1.9.0)** of the game, running on the **Ryujinx** emulator on a Windows PC.
You both walk around in the same Hyrule, see each other, fight the same enemies and share your progress. A launcher
does the installing for you.

This is not the well-known Breath of the Wild multiplayer mod for the Wii U version and Cemu. It is a separate
project, and the two do not work together. See [the FAQ](#is-this-the-same-as-the-wii-u--cemu-multiplayer-mod).

> **No game files or keys are included.** You need your own legally dumped copy of the game and your own keys. Both
> players do.
>
> **We do not support piracy.** Please buy the game. We don't share, link to or help you find games, updates, firmware
> or keys, and we don't help with pirated copies.

**[Download the latest release](https://github.com/wesssaa/botw-switch-coop/releases/latest)** ·
[Install it](#installing-step-by-step) · [Play together](#playing-together) · [Fix a problem](#fixing-problems) ·
[Privacy](PRIVACY.md) · [Disclaimer](DISCLAIMER.md)

## Contents

- [Early development](#early-development)
- [What you need](#what-you-need)
- [Installing, step by step](#installing-step-by-step)
- [Playing together](#playing-together)
- [What you share and what stays yours](#what-you-share-and-what-stays-yours)
- [How each feature works](#how-each-feature-works)
- [Controls](#controls)
- [Launcher settings](#launcher-settings)
- [Updating](#updating)
- [Your saves and backups](#your-saves-and-backups)
- [Fixing problems](#fixing-problems)
- [FAQ](#faq)
- [Building from source](#building-from-source)
- [Credits](#credits)
- [License and legal](#license-and-legal)

## Early development

This mod is young and changes quickly. Expect bugs.

**The basics work:** connecting, seeing each other, a shared world and shared progress.

**Still shaky:**

- Newer parts have had little testing in real play: giving several items at once, arrows shot by your friend, objects
  moved with runes, trees and broken objects after loading, enemies that appear at night, and long-distance teleports.
- We have not played the whole story from start to finish with this version. A quest or puzzle may get stuck.
- The other player can stutter or briefly be in the wrong place, especially on a slow connection or PC.

**Back up your save before you start**, and again now and then. [Here is how](#your-saves-and-backups). If something
goes wrong, a [bug report](#how-do-i-report-a-problem) helps a lot.

## What you need

Each player needs all of this on their own PC:

| What | Details |
| --- | --- |
| A Windows PC | Windows 10 or 11, 64-bit. It has to run Breath of the Wild well in Ryujinx by itself. |
| [Ryujinx](https://git.ryujinx.app/) | Already set up with your own keys (`prod.keys`) and firmware. |
| Breath of the Wild | Your own legal dump of the Switch version, as an `.nsp` or `.xci` file. |
| The 1.9.0 update | Your own dump, as an `.nsp` file. Other game versions do not work. |
| A controller | Set up in Ryujinx as Player 1. |
| Internet | Needed for the first installation and for updates. |
| A private VPN | Only if you are not in the same home. We tested [Radmin VPN](https://www.radmin-vpn.com/), and it works. See [Connecting](#connecting-to-each-other). |

This project does not provide the game, the update, firmware or keys, and cannot help you find them. Please don't ask
for them in the issues.

You must both use **the same version** of this mod.

## Installing, step by step

The host and the friend both do this once. This is the launcher:

![The launcher: choose I'm hosting or I'm joining a friend, then press Play](docs/images/launcher.png)

1. **Check that the game works without the mod.** Start Breath of the Wild in Ryujinx, see that it runs, and close
   Ryujinx.
2. **Download `BotwCoopLauncher.exe`** from the
   [latest release](https://github.com/wesssaa/botw-switch-coop/releases/latest). That one file is enough.
3. **Put it in a normal folder of its own**, for example `C:\BOTW Coop`. Don't start it from inside a zip file or a
   temporary folder.
4. **Start the launcher.** Windows may show a blue SmartScreen window; read [this](#windows-protected-your-pc) first.
   You can switch the language with **EN | NL**.
5. **Let it fetch the mod.** The launcher tells you that `botw-coop-mod-nl.zip` is missing and offers to fetch it from
   this repository. Choose **Yes**. Leave the zip next to the launcher and don't unpack it.
6. **Open Settings** and choose:
   - your emulator (`Ryujinx.exe`);
   - your base game (`.nsp` or `.xci`);
   - the 1.9.0 update (`.nsp`).

   Leave **Ignore Missing Services** turned on, because game version 1.9.0 needs it in Ryujinx. Click **Save**.
7. **Choose a profile for co-op.** A window called "A separate profile for co-op" appears. Take
   **Create new profile**. Your own game then stays where it is, and you start co-op with an empty game.
8. **Click Install / update.** The launcher reads the files it needs from your own game without changing them, and
   builds the mod on your PC. The first time this takes a few minutes, because it also downloads Python.

> [!WARNING]
> Don't choose the profile you use for your own Zelda game. Co-op would start from a copy of that game, everything you
> achieved in it would be shared with your friend, and that cannot be undone.

## Playing together

One of you is the **host**. The host's PC runs a small server, and the friend connects to it. There is no central
server and no account.

### Connecting to each other

**In the same home network:** you don't need anything extra.

**Over the internet:** use a private VPN, which makes two PCs act as if they are on the same home network.

| VPN | Tested by us? |
| --- | --- |
| [Radmin VPN](https://www.radmin-vpn.com/) | **Yes, it works.** We play with it ourselves. Free, for Windows. |
| [ZeroTier](https://www.zerotier.com/), [Tailscale](https://tailscale.com/) | Not tested. They may work, but we can't promise it. |

If you are not sure which one to take, use Radmin VPN. It goes like this:

1. Both install Radmin VPN.
2. The host creates a network with a name and a strong password.
3. The friend joins that network with the same name and password.
4. You should now see each other in the Radmin VPN window.
5. The host opens **Settings** in the launcher and ticks **Play over the internet with a VPN**. Without it, the server
   only listens on the home network.

Only let people you trust into that VPN network. You don't need to open a port in your router, and please don't: the
server is not made to face the open internet.

**What is that address?** An IP address is a number that lets one PC find another. The launcher shows the host which
one to share. It looks like `192.0.2.x` on a home network or `26.x.x.x` with Radmin VPN (these are only examples).
Send it to your friend in a private message and never post it in public.

### If you are the host

1. Start your VPN, if you use one.
2. In the launcher, choose **I'm hosting**.
3. Fill in **Your name**. Your friend sees it in the game.
4. Fill in a **Game password**. It is optional, but recommended. Use letters without accents and no spaces.
5. Decide whether you can hurt each other with the **Hitting each other** switch. It is off by default, and your choice
   counts for both of you.
6. Click **Copy** next to your address and send it to your friend, together with the password.
7. Click **Play**.

The first time, Windows may ask whether Python may use the network. Allow it on **private networks**. Python runs the
small server.

### If you are the friend

1. Start your VPN, if you use one.
2. In the launcher, choose **I'm joining a friend**.
3. Fill in the host's address, the same game password, and your own name.
4. Click **Test** to see whether you can reach the host. The host has to have clicked **Play** first.
5. Click **Play**.

The address you type is readable on screen, so cover it if you are streaming.

### In the game

The first time, both choose **New Game**. Later you both continue your co-op save. Once you are in the world you see
"Coop: connected", and a little later you see each other. If the connection drops, the mod keeps trying to reconnect by
itself.

You can also choose **Two players on this PC**. That runs the game twice, so it needs a very strong PC.

## What you share and what stays yours

| Shared by both of you | Your own |
| --- | --- |
| Time of day, weather and the Blood Moon | Weapons, materials, food and the rest of your bag |
| Shrines, towers and Divine Beasts | Hearts and stamina |
| Quest progress and quest rewards | Contents of treasure chests |
| Spirit Orbs, Korok seeds and Champion abilities: you both get them | Heart Containers |
| Rupees: one wallet | One-of-a-kind weapons |
| New clothing and key items: you both get them | Small keys |
| Map stamps and coloured pins | Your horses and motorcycle |
| Defeated enemies and picked-up items in the world | What you are wearing and holding |

## How each feature works

### Seeing each other

Your friend is a moving Link in your world with their own clothes, weapons, shield and bow. You see them walk, climb,
swim, glide, ride and fight, up to about 500 metres away. You can see where they are on the map and minimap. The mod can
also show their name and online status in the pause menu, their distance and direction near the minimap, and their
hearts above their head.

### Giving items

1. Open your bag and press **A** on an item.
2. Choose **Give to** followed by your friend's name.
3. If you have more than one, choose how many: left and right change it by 1, up and down by 10. Pressing left at 1
   jumps to everything you can give. Hold a direction to go faster.
4. Press **A** to give, or **B** to go back.

A single item or a cooked meal is offered straight away, without choosing a number.

Your friend gets a question: hold the **left stick** in for 1.5 seconds for yes, or the **right stick** for no. If their
bag is full they can make room first. Without an answer the offer ends after 5 minutes.

You can give weapons, bows, shields, clothing, arrows, materials and food. Special items such as the Master Sword
cannot be given. You can give a weapon, bow or shield while you have it equipped, but clothing you are wearing has to
come off first. Of the arrow type you have equipped, you always keep one.

### Teleporting

- **Go to your friend:** hold the **left stick** in for 1.5 seconds.
- **Ask your friend to come to you:** hold the **right stick** in for 1.5 seconds.

Your friend has to agree first. You can turn that question off with **Teleport only with permission** in the
launcher's **Co-op options**. If you are close (up to 250 metres), you land next to your friend. Further away you may
travel to a shrine or tower near them first. If it can't happen right now, for example during a cutscene, the mod
waits. Hold the same stick again to cancel your request. It does not work in the Trial of the Sword.

When your friend enters a shrine or a Divine Beast, you are asked whether you want to join.

### Rescuing

If you die and no fairy or Mipha's Grace saves you, your friend can bring you back with three hearts, wherever they
are in the world. This happens by itself. Your friend has to be connected and alive, and after a rescue it takes two
minutes before they can do it again. If your friend is the one who defeated you, there is no rescue.

### Fighting

Enemies have the same health and position for both of you, so you can fight them together. Tough enemies (silver and
gold ones, Lynels, Hinoxes, Taluses and Moldugas) drop loot for both players if you are both nearby. Normal enemies
drop their loot once, so share it.

**Hitting each other** is off by default. Swords, arrows and bombs then do nothing to your friend. Only the host can
turn it on, on the main screen under **I'm hosting**, and it counts for both players from the next time the host clicks
Play. When it is on, you can block your friend's hits from the front by holding **ZL** with a shield.

### Runes

Your friend sees what you do with Magnesis, Stasis, Cryonis and Remote Bombs: moved objects move for both of you, and
ice blocks appear for both. You each use your own bombs.

### Trees and broken objects

A tree you cut down or a crate you break is also gone for your friend. As long as one of you is nearby, it stays that
way. When nobody is around, things come back when the game would normally bring them back, and always with a Blood
Moon.

### Treasure chests

Chests are per player. If your friend opens one, you can still open it yourself and get its contents.

### Quests, shrines, towers and Koroks

When one of you moves a quest forward, it moves forward for both. If your friend completes a shrine, you get a Spirit
Orb too. If your friend finds a Korok, you also get the seed. Freeing a Divine Beast gives you both the Champion's
ability. Some cutscenes start for both of you when you are close together, and you can follow conversations your
friend has with characters. You can change that last part in **Co-op options**.

### Money

You have one wallet together. What one player earns or spends counts for both. The first time you connect, the wallet
starts with the higher of your two amounts.

### Horses, motorcycle and paraglider

You see your friend ride and glide. Everyone has their own horses and motorcycle, and you can't ride your friend's.

## Controls

![A game controller. Left stick, hold 1.5 seconds: teleport to your friend or answer yes. Right stick, hold 1.5 seconds: ask your friend to come or answer no. A on an item in your bag: give it to your friend. Minus: map with your friend and shared pins.](docs/images/controls.png)

| Button | What it does |
| --- | --- |
| Hold the left stick in for 1.5 s | Teleport to your friend, or say **yes** |
| Hold the right stick in for 1.5 s | Ask your friend to come, or say **no** |
| **A** on an item in your bag, then **Give to** | Give something to your friend |
| **ZL** with a shield | Block hits, including your friend's if hitting each other is on |

A short press on a stick still does what it does in the normal game. The **Controls…** button in the launcher shows an
overview.

## Launcher settings

| Setting | What it does | Default |
| --- | --- | --- |
| Hitting each other | You can hurt each other. Only the host chooses. | Off |
| Unbreakable weapons | Weapons never break. | On |
| Game password | Only people with this password can join. The same for both. | Empty |
| Ryujinx profile for co-op | The profile that co-op uses. The game won't start without one. | You choose |
| Play over the internet with a VPN | The host's server also listens on the VPN address. | Off |
| Ignore Missing Services | Ryujinx setting that game version 1.9.0 needs. | On |
| Teleport only with permission | Your friend has to say yes first. | On |
| Show partner in the game | Name, distance, direction and hearts in the game. | On |
| Partner panel | A small extra window over the game with information about your friend. | Off |
| Conversations with characters | Each on your own, by invitation, or shared. | Shared |

Other buttons:

- **Performance…** changes Ryujinx settings for Zelda only.
- **New co-op game…** lets the host start over. The old shared progress is kept in a dated folder.
- **Previous version** goes back to the version you had before an update.
- **Logs to send** collects log files for a bug report.
- **Uninstall** removes the mod from the emulator.

## Updating

At every start the launcher checks whether this repository has a newer release. It asks before it installs an update.
It compares every download with the checksum published in the release and refuses files that don't match.

Update **together**: two different versions can't play with each other.

The launcher can also offer a newer version of Ryujinx. It asks first and keeps your old one.

## Your saves and backups

- The launcher only starts the game with the Ryujinx profile you chose for co-op.
- In that profile, the mod plays in its own `coop` folder. The first time it copies the existing Zelda save of that
  profile, if there is one. The original is only read.
- The host's PC also keeps the shared progress, in `%LOCALAPPDATA%\BotwCoop\parties`.

**Making a backup:**

1. Close the game, Ryujinx and the launcher.
2. Start Ryujinx, choose your co-op profile, right-click Breath of the Wild and choose **Open User Save Directory**.
3. Close Ryujinx and copy that whole folder to a safe place.
4. The host also copies `%LOCALAPPDATA%\BotwCoop\parties`. You can paste that text into the address bar of Windows
   Explorer.

Keep the save and the shared progress from the same moment together. Back up your own Zelda save too if it matters to
you.

## Fixing problems

### Windows protected your PC

This message is from SmartScreen. It appears because the launcher is new and has no paid digital signature, so Windows
doesn't know it. Don't turn SmartScreen off. Check the file instead:

1. Make sure you downloaded it from the
   [Releases page of this repository](https://github.com/wesssaa/botw-switch-coop/releases) and nowhere else.
2. Open PowerShell in the folder with the file and run `Get-FileHash .\BotwCoopLauncher.exe`.
3. Compare the result with the SHA-256 value that GitHub shows next to the file on the Releases page.

If they are different, delete the file. If they match, you have the file that was published here, and **More info** in
the SmartScreen window lets you decide to run it. If you don't trust it, don't run it: the source code is here, so you
can [build it yourself](#building-from-source).

### Controlled folder access blocks Ryujinx

Windows can protect folders such as Documents, so that programs can't write in them. If Ryujinx is inside such a
folder, Windows shows a message that it was blocked. Move Ryujinx and leave the protection on:

1. Close Ryujinx and the launcher.
2. Move the whole Ryujinx folder out of Documents, for example to `%LOCALAPPDATA%\Programs`. Don't use
   `Program Files`.
3. Choose the moved `Ryujinx.exe` again in the launcher's **Settings**.
4. Make new shortcuts if you had any.

In a normal installation your saves are in `%APPDATA%\Ryujinx`, and they stay there. If there is a folder called
`portable` next to `Ryujinx.exe`, your saves are in that folder and move along with it.

You never have to turn off antivirus software or add an exception for this mod.

### My friend can't connect

Check these in order:

1. The host clicked **Play** and the game is running.
2. You are both online in the same VPN network and can see each other there.
3. The host ticked **Play over the internet with a VPN** in Settings and clicked Play again after that.
4. The address and the password are exactly right. Copy them again.
5. Windows Firewall on the host's PC allows Python on private networks.
6. The **Test** button on the friend's PC.

### Messages in the game

| Message | What to do |
| --- | --- |
| Coop: version mismatch | You have different versions. Both update. |
| Coop: password rejected by server | The two passwords differ. Type them again. |
| Coop: server needs a password | The host set a password. Ask for it. |
| Coop: server is full | Two players are already connected. |
| Coop: connection lost, retrying... | Wait a moment. If it stays, check the VPN and whether the host is still playing. |

### The launcher doesn't start the game

- **No co-op profile:** choose or create one. The launcher checks this to protect your other saves.
- **Ryujinx is already open:** close it first.
- **Keys not found:** Ryujinx has to be set up with your own `prod.keys`. Start your game in Ryujinx without the mod
  first.
- **The server's port is in use:** another copy of the co-op server is still running. Close the other launcher or
  restart your PC.

### The mod can't be downloaded

Check your internet connection and try again. If the launcher says it can't write in its own folder, move it to a
normal folder such as `C:\BOTW Coop`. You can also download `botw-coop-mod-nl.zip` from the same release yourself and
put it next to the launcher, without unpacking it.

### The game stops after a few minutes

Turn on **Ignore Missing Services** in the launcher's Settings.

### The game asks for a controller or closes

Set up only **Player 1** in Ryujinx. Each PC has one player, so Player 2 and higher have to be off. The launcher warns
you about this.

### It runs slowly

First check how the game runs without the mod. Then look at **Performance…** in the launcher. The host's PC also runs
the server, so let the player with the stronger PC host.

### How do I report a problem?

Click **Logs to send**. It puts a zip file on your desktop. Nothing is sent by itself. Look through it before you
share it, because logs can contain player names. Then open an
[issue](https://github.com/wesssaa/botw-switch-coop/issues) and describe what you both did and saw, and which version
you use. Never post your address, password, keys, game files or saves.

## FAQ

### Is this the same as the Wii U / Cemu multiplayer mod?

No. The mod that was in the news in 2023 is for the **Wii U** version of the game on the **Cemu** emulator, and is made
by other people. This one is for the **Switch** version on **Ryujinx** and is for two players. A player with one can't
join a player with the other.

### Does it work on a real Nintendo Switch?

No. It is made for an emulator on a PC and isn't tested or supported on a console.

### Can we play with more than two people?

No. The server accepts two players.

### Can I use another emulator?

Ryujinx on Windows is the only emulator we currently test. **Eden** on Windows is experimental: the launcher can
install to it and earlier versions of this mod ran on it, but the current version hasn't been checked there. The
launcher also can't check your profile in Eden, so make sure your co-op profile is active there before you play. Other
Switch emulators and Android aren't supported. Cemu can't work, because it runs the Wii U version.

### Does it work on Linux, Mac or Steam Deck?

The launcher is for Windows only. Other systems aren't supported.

### Do we both need the game?

Yes. Each player needs their own legal copy, dumped by themselves.

### Will it touch my own Zelda save?

Not if you create a separate co-op profile, as the launcher recommends. If you choose a profile that already has a
Zelda game, co-op starts from a copy of it and shares that progress with your friend. Make a backup either way.

### Can we play with voice chat?

Not in the mod. Use any voice app you like.

### Is it safe?

The source code is public, and the launcher checks what it downloads. Still, no one can promise that software has no
mistakes. Download it only from this repository. [PRIVACY.md](PRIVACY.md) says what it connects to.

### Can you send me the game, the update or the keys?

No. We do not support piracy. Please don't ask for these files, or share them or links to them, in issues or
discussions. Such posts will be removed.

### Is it legal?

This project contains no game files or keys, and you need your own copy of the game. Laws about emulators and dumping
games differ per country, so check your own. This is not legal advice.

### Does it cost anything?

No.

### How do I remove it?

Click **Uninstall** in the launcher and delete the launcher's folder. The launcher's working files stay in
`%LOCALAPPDATA%\BotwCoop`. You can delete that folder too, but on the host's PC **it also contains your shared
progress**.

## Building from source

You don't need this to play.

- **Plugin** (`plugin/`): MSYS2 with devkitPro (devkitA64). exlaunch is included in `third_party/exlaunch`. In an
  MSYS2 shell: `bash plugin/build.sh "<project folder>"`. The result is `build/deploy/subsdk9`.
- **Launcher** (`tools/launcher/`): .NET 10 SDK, then
  `dotnet publish tools/launcher/BotwCoopLauncher.csproj -c Release`.
- **Generator scripts** (`tools/build_*.py`, `gamedata_names.py`, `audit_quest_objects.py`): Python 3 with `oead` and
  `rstb`. The launcher runs these on the player's PC.
- **Server** (`tools/relay.py`): `python tools/relay.py --host <address> --password <password>`. It uses TCP port
  47800. Tests: `python tools/test_relay.py`. `tools/testmaat.py` is a fake second player for testing with one game.
- **Release**: `tools/make-release.ps1` builds the mod zip and the launcher. `tools/make-release-nl.ps1` prepares
  `update.json`.

The plugin, server and launcher belong together, so always update all three. Most code comments are in French or
Dutch.

## Credits

- **[dorianskyfr](https://github.com/dorianskyfr/BOTW-COOP-mod)** made BOTW-COOP-mod, the original this project is
  based on.
- **[exlaunch](https://github.com/shadowninja108/exlaunch)** by shadowninja108 is the framework the plugin is built
  on.
- **[oead](https://github.com/zeldamods/oead)** and **[rstb](https://github.com/zeldamods/rstb)** by the zeldamods
  community read and build the game's file formats.
- **[LibHac](https://git.ryujinx.app/ryubing/libhac)** by Alex Barney and the Ryujinx team lets the launcher read your own game files.
- The Ryujinx team, and everyone who documented how Breath of the Wild works.

This fork adds the launcher in English and Dutch, automatic updates and extra co-op features. AI tools were used to help
write the code and the texts.

## License and legal

The code is available under the MIT License, see [LICENSE](LICENSE). There are exceptions, listed in
[NOTICE](NOTICE): exlaunch and a few files based on it are GPL-2.0, and so is the compiled plugin (`subsdk9`).

This is an unofficial fan project. It is not made, approved or supported by Nintendo or by the Ryujinx team. *The
Legend of Zelda* and *Breath of the Wild* are trademarks of Nintendo. See [DISCLAIMER.md](DISCLAIMER.md) and
[PRIVACY.md](PRIVACY.md).

We do not support or condone piracy. This project is only for people who own the game.
