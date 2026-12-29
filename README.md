# BotW Switch Co-op: online multiplayer for Zelda: Breath of the Wild (Switch version, Ryujinx)

[![Website: open](https://img.shields.io/badge/website-visit-7cc5e8)](https://wesssaa.github.io/botw-switch-coop/)
[![Status: early development](https://img.shields.io/badge/status-early%20development-orange)](#early-development)
[![Latest release](https://img.shields.io/github/v/release/wesssaa/botw-switch-coop?label=latest%20release)](https://github.com/wesssaa/botw-switch-coop/releases/latest)
[![Launcher downloads](https://img.shields.io/github/downloads/wesssaa/botw-switch-coop/BotwCoopLauncher.exe?label=launcher%20downloads)](https://github.com/wesssaa/botw-switch-coop/releases)
[![Game version 1.9.0](https://img.shields.io/badge/game%20version-1.9.0-blue)](#what-you-need)
[![Platform: Windows, Ryujinx](https://img.shields.io/badge/platform-Windows%20%7C%20Ryujinx-informational)](#what-you-need)
[![License](https://img.shields.io/github/license/wesssaa/botw-switch-coop)](#license-and-legal)

![BotW Switch Co-op: play Breath of the Wild online with friends](docs/images/banner.jpg)

Play *The Legend of Zelda: Breath of the Wild* online with friends. This free fan-made BotW multiplayer mod adds
**online co-op for up to four players** to the **Nintendo Switch version (1.9.0)** of the game, running on the **Ryujinx**
emulator on Windows PCs.
You walk around in the same Hyrule, see each other, fight the same enemies, play minigames and share your progress. A
launcher does the installing for you.

This is not the well-known Breath of the Wild multiplayer mod for the Wii U version and Cemu. It is a separate
project, and the two do not work together. See [the FAQ on the website](https://wesssaa.github.io/botw-switch-coop/faq.html).
Looking for another way to play together? We [compare the Breath of the Wild multiplayer mods](https://wesssaa.github.io/botw-switch-coop/botw-multiplayer-switch.html),
including the ones for Cemu, split screen and the PC version.

> **No game files or keys are included.** You need your own legally dumped copy of the game and your own keys. Both
> players do.
>
> **We do not support piracy.** Please buy the game. We don't share, link to or help you find games, updates, firmware
> or keys, and we don't help with pirated copies.

**[Download the latest release](https://github.com/wesssaa/botw-switch-coop/releases/latest)** ·
**[Setup guide](https://wesssaa.github.io/botw-switch-coop/setup-guide.html)** ·
**[Troubleshooting](https://wesssaa.github.io/botw-switch-coop/troubleshooting.html)** ·
**[FAQ](https://wesssaa.github.io/botw-switch-coop/faq.html)** · [What it works with](#what-it-works-with) ·
[Install it](#installing-step-by-step) · [Play together](#playing-together) · [Fix a problem](#fixing-problems) ·
[Privacy](PRIVACY.md) · [Disclaimer](DISCLAIMER.md)

## Contents

- [Early development](#early-development)
- [What you need](#what-you-need)
- [What it works with](#what-it-works-with)
- [Installing, step by step](#installing-step-by-step)
- [Playing together](#playing-together)
- [What you share and what stays yours](#what-you-share-and-what-stays-yours)
- [How each feature works](#how-each-feature-works)
- [Controls](#controls)
- [Launcher settings](#launcher-settings)
- [Updating](#updating)
- [Your saves and backups](#your-saves-and-backups)
- [Fixing problems](#fixing-problems)
- [Building from source](#building-from-source)
- [Credits](#credits)
- [License and legal](#license-and-legal)

## Early development

This mod is young and changes quickly. Expect bugs.

**The basics work:** connecting, seeing each other, a shared world and shared progress.

**Still shaky:**

- Three or four players: we tested this with simulated players, not yet with four real people.
- Minigames: we haven't played them online together yet.
- New in V1.4 and only tested with simulated players: smoother movement of your friend, Goron cannons that turn for
  everyone, story cutscenes together, the new teleport effect and the Korok Leaf.
- Controls: we haven't tested every controller, not a real DualShock 4, and not switching between two real controllers while you play.
- Newer parts have had little testing in real play: giving several items at once, arrows shot by your friend, objects
  moved with runes, trees and broken objects after loading, enemies that appear at night, long-distance teleports, and
  shared fire, weather and Blood Moons.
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
| A controller, or a keyboard and mouse | You choose it in the launcher, under **Settings > Controls**. |
| Internet | Needed for the first installation and for updates. |
| A private VPN | Only if you are not in the same home. We use [Radmin VPN](https://www.radmin-vpn.com/). See [the other options](#ways-to-connect). |

This project does not provide the game, the update, firmware or keys, and cannot help you find them. Please don't ask
for them in the issues.

Everyone must use **the same version** of this mod.

## What it works with

**Works** means that we play with it ourselves. Everything else says how sure we are.

### Emulators

| Emulator | Does it work? | Good to know |
| --- | --- | --- |
| [Ryujinx](https://git.ryujinx.app/) (Ryubing) on Windows | **Works** | This is what we play and test on. |
| Eden on Windows | **Might work**, not tested | The launcher can install to it, and older versions of this mod ran on it. We haven't tried the current version. The launcher can't check your profile in Eden, so make sure that your co-op profile is active there before you play. |
| One player on Ryujinx, the other on Eden | **Might work**, not tested | The server makes no difference between them. |
| Kenji-NX on Windows | **Might work**, not tested | It is based on Ryujinx. It may also use the same data folder, so back up your saves first. |
| Any emulator on Linux, Mac or Steam Deck | **Probably not** | The launcher is for Windows only. |
| Citron, Sudachi, Suyu, Torzu and other emulators based on yuzu | **Probably not** | The launcher doesn't know them, and we haven't tried them. |
| Emulators on Android | **Probably not** | Not made for it and never tried. |
| A real Nintendo Switch | **No** | Not made for it. |
| Cemu | **No** | Cemu runs the Wii U version, which is a different program. |

### Ways to connect

| Connection | Does it work? | Good to know |
| --- | --- | --- |
| [Radmin VPN](https://www.radmin-vpn.com/) | **Works** | This is what we play with. Free, for Windows. |
| The same home network, by cable or Wi-Fi | **Should work** | The mod is made for it, but we haven't played with two PCs in one house yet. |
| [ZeroTier](https://www.zerotier.com/) or [Tailscale](https://tailscale.com/) | **Might work**, not tested | The launcher recognizes both. |
| Hamachi, or your own WireGuard or OpenVPN | **Probably not** | The launcher doesn't recognize these, so the host's server doesn't listen on them. |
| A VPN that only hides your address | **No** | It doesn't put you and your friend in one network. |
| Opening a port in your router, or a tunnel such as ngrok or playit.gg | **No** | Please don't. The server is not made to face the open internet. |
| Nintendo Switch Online or the LDN multiplayer in Ryujinx | **No** | The mod uses its own server. |

Did you try something that says "might work"? Tell us in an [issue](https://github.com/wesssaa/botw-switch-coop/issues),
whether it worked or not.

## Installing, step by step

The host and every friend do this once. This is the launcher:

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
6. **Open Settings** and choose, under **Files**:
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

One of you is the **host**. The host's PC runs a small server, and up to three friends connect to it. They all use the
same address and password. There is no central server and no account.

### Connecting to each other

**In the same home network:** you don't need anything extra.

**Over the internet:** use a private VPN, which makes two PCs act as if they are on the same home network. We use Radmin
VPN. [This table](#ways-to-connect) shows what else might work. With Radmin VPN it goes like this:

1. Both install Radmin VPN.
2. The host creates a network with a name and a strong password.
3. The friend joins that network with the same name and password.
4. You should now see each other in the Radmin VPN window.
5. The host opens **Settings > Playing together** in the launcher and ticks **Play over the internet with a VPN**.
   Without it, the server only listens on the home network.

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
5. Decide whether you can hurt each other with the **Friendly fire** switch. It is off by default, and your choice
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
itself. If the host stays away, the friends' games pause, save and close after five minutes.

## What you share and what stays yours

| Shared by everyone | Your own |
| --- | --- |
| Time of day, weather and the Blood Moon | Weapons, materials, food and the rest of your bag |
| Shrines, towers and Divine Beasts | Hearts and stamina |
| Quest progress and quest rewards | Contents of treasure chests |
| Spirit Orbs, Korok seeds and Champion abilities: you both get them | Heart Containers |
| Rupees: one wallet | One-of-a-kind weapons |
| New clothing and key items: you both get them | Small keys |
| Map stamps and coloured pins | Your horses and motorcycle |
| Defeated enemies and picked-up items in the world | What you are wearing and holding |

The website has [the full list](https://wesssaa.github.io/botw-switch-coop/what-is-shared.html), also for bosses, Guardians and fire.

## How each feature works

### Seeing each other

Your friend is a moving Link in your world with their own clothes, weapons, shield and bow. You see them walk, climb,
swim, glide, ride and fight, up to about 500 metres away. You can see where they are on the map and minimap. The mod can
also show their name and online status in the pause menu and their hearts above their head. At the bottom of the screen
you see who is playing: **P1** (blue) is always the host, then **P2** (red), **P3** (green) and **P4** (yellow).

### Giving items

1. Open your bag and press **A** on an item.
2. Choose **Give to** followed by your friend's name. With three or four players, you first pick a friend.
3. If you have more than one, choose how many: left and right change it by 1, up and down by 10. Pressing left at 1
   jumps to everything you can give. Hold a direction to go faster.
4. Press **A** to give, or **B** to go back.

A single item or a cooked meal is offered straight away, without choosing a number.

Your friend gets a question: hold the **left stick** in for 1.5 seconds for yes, or the **right stick** for no. On a
keyboard that is **C** for yes and **V** for no. If their bag is full they can make room first. Without an answer the offer ends after 5 minutes.

You can give weapons, bows, shields, clothing, arrows, materials and food. Special items such as the Master Sword
cannot be given. You can give a weapon, bow or shield while you have it equipped, but clothing you are wearing has to
come off first. Of the arrow type you have equipped, you always keep one.

### Teleporting

- **Go to your friend:** hold the **left stick** in for 1.5 seconds, or **C** on a keyboard.
- **Ask your friend to come to you:** hold the **right stick** in for 1.5 seconds, or **V** on a keyboard.

Your friend has to agree first. You can turn that question off with **Teleport only with permission** in the
launcher's **Co-op options**. You arrive next to your friend, with a loading screen if they are far away. If your friend is
climbing or gliding, you join them with the same speed. With three or four players, you first pick a friend. If it can't happen right now, for example during a cutscene, the mod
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

Lynels, Hinoxes, Taluses, Stalnoxes and Moldugas are different: each of you fights your own copy. When you fight the
same one together, its health goes down for all of you.

**Friendly fire** is early in development and off by default. Swords, arrows and bombs then do nothing to your friend. Only the host can
turn it on, on the main screen under **I'm hosting**, and it counts for both players from the next time the host clicks
Play. When it is on, you can block your friend's hits from the front by holding **ZL** with a shield.
The gust of a Korok Leaf knocks your friend over, without damage.

### Minigames

Open the system menu, where Save and Load are, and choose **Minigames**. Play alone against the clock, or
invite the others: they get a question and can say no.

| Minigame | What you do |
| --- | --- |
| Shield surfing | Race down a long half-pipe through 17 gates. Everyone gets the same fast shield. |
| Paraglider race | Glide through nine gates. Everyone flies at the same steady speed. |
| Climbing race | Reach the top first. |
| Archery | Hit as many targets as you can. Everyone gets the same bow. |

Everyone has the same hearts and stamina during a minigame. The game saves first. Afterwards it loads that save again,
so your own items, hearts, stamina and rupees come back, and nothing from the minigame ends up in your save.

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

![A game controller. Left stick, hold 1.5 seconds: ask to go to your friend or answer yes. Right stick, hold 1.5 seconds: ask your friend to come or answer no. A on an item in your bag: give it to your friend, who says yes first. Minus: map with your friend and shared pins. With a keyboard, C is the left stick, V the right stick, E is A and M is the map.](docs/images/controls.png)

### Co-op

| Controller | Keyboard | What it does |
| --- | --- | --- |
| Hold the left stick in for 1.5 s | Hold **C** | Ask to go to your friend, or say **yes** |
| Hold the right stick in for 1.5 s | Hold **V** | Ask your friend to come, or say **no** |
| **A** on an item in your bag, then **Give to** | **E** | Give something to your friend. They say **yes** first |
| **ZL** with a shield | **Q** | Block hits, including your friend's if friendly fire is on |

A short press on a stick still does what it does in the normal game. These are the names on a Switch controller. The
game shows the buttons you really use: your own keys, or Xbox, PlayStation or Switch buttons.

### Keyboard and mouse

Choose **Keyboard and mouse** in the launcher, under **Settings > Controls**. These are the default keys. You can change
them there, except F7, Alt and Esc.

| Key | What it does |
| --- | --- |
| **W A S D**, and move the mouse | Walk, and look around |
| **Shift**, **Space**, **C** | Run, jump, crouch |
| **T** | Hold to sprint while whistling |
| Left mouse button | Attack |
| Right mouse button | Bow: hold to aim, let go to shoot. **Shift** cancels the shot |
| **Q** or the front side button | Shield, and aim at an enemy |
| **F** or the back side button | Use your rune |
| **R** | Throw your weapon |
| **1**, **2**, **3**, **4** | Shields, runes, bows, weapons. Hold the key, scroll to what you want and let go |
| Scroll | Next weapon. While aiming: next arrow |
| **E** | Use, talk, pick up |
| **Tab**, **M** | Menu, map |
| **G** | Whistle |
| **V** or press the wheel | Scope |
| **F7** | Show or hide an overview of your keys |
| **Alt** or **Esc** | Get the mouse pointer back. Click in the game to go on |

- **In menus:** move the mouse or scroll to choose, click left to select and click right to go back. On the map you drag
  with the mouse and zoom with the wheel.
- **On a motorcycle or horse, and with Magnesis,** some keys do something else. The mod switches by itself. The launcher
  shows these keys too, and [the website lists them](https://wesssaa.github.io/botw-switch-coop/setup-guide.html#controls).
- **The overview** can be moved: press Alt and drag it. Pull a corner to make it larger or smaller.
- **Keep the launcher open** while you play, or the mouse stops working.
- **Your own keys stay.** An update only changes keys if you never changed them yourself.

### Controllers

A new controller is picked by itself, and you can switch your usual controller on after the game has started. You choose
it and set its buttons under **Settings > Controls**.

## Launcher settings

| Setting | What it does | Default |
| --- | --- | --- |
| Friendly fire | You can hurt each other. Only the host chooses. Early in development. | Off |
| Unbreakable weapons | Weapons never break. | On |
| Game password | Only people with this password can join. The same for both. | Empty |
| Ryujinx profile for co-op | The profile that co-op uses. The game won't start without one. | You choose |
| Play over the internet with a VPN | The host's server also listens on the VPN address. | Off |
| Ignore Missing Services | Ryujinx setting that game version 1.9.0 needs. | On |
| Teleport only with permission | Your friend has to say yes first. | On |
| Show partner in the game | Name and hearts in the game. | On |
| Partner panel | A small extra window over the game with information about your friend. | Off |
| Conversations with characters | Each on your own, by invitation, or shared. | Shared |

More in Settings:

The settings are in five parts: **Files**, **Controls**, **Playing together**, **Performance** and **Other**.

- **Performance** changes Ryujinx settings for Zelda only.
- **New co-op game** lets the host start over. The old shared progress is kept in a dated folder.
- **Backup of your settings** makes a copy, or restores an older one.
- **Something not working?** shows the log, or collects log files for a bug report.
- **Remove the mod** removes the mod from the emulator. The launcher's working files stay in `%LOCALAPPDATA%\BotwCoop`. On the
  host's PC that folder **also contains your shared progress**, so think before you delete it.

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

Other questions? See [the FAQ on the website](https://wesssaa.github.io/botw-switch-coop/faq.html).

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
| Coop: server is full | Four players are already connected. |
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

Choose your controller in the launcher under **Settings > Controls**. Set up only **Player 1** in Ryujinx. Each PC has one player, so Player 2 and higher have to be off. The launcher warns
you about this.

### The mouse doesn't work, or the pointer is gone

Keep the launcher open while you play and click in the game. The pointer is hidden on purpose: press **Alt** or **Esc** to
get it back. Press **F7** to see what each key does.

### It runs slowly

First check how the game runs without the mod. Then look at **Settings > Performance** in the launcher. The host's PC also runs
the server, so let the player with the stronger PC host.

### How do I report a problem?

Open **Settings > Other** and click **Make a file**. It puts a zip file on your desktop. Nothing is sent by itself. Look through it before you
share it, because logs can contain player names. Then open an
[issue](https://github.com/wesssaa/botw-switch-coop/issues) and describe what you both did and saw, and which version
you use. Never post your address, password, keys, game files or saves.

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

This fork adds the launcher in English and Dutch, automatic updates and extra co-op features. The ideas
are mine, and the code and texts were made with the help of AI.

## License and legal

The code is available under the MIT License, see [LICENSE](LICENSE). There are exceptions, listed in
[NOTICE](NOTICE): exlaunch and a few files based on it are GPL-2.0, and so is the compiled plugin (`subsdk9`).

This is an unofficial fan project. It is not made, approved or supported by Nintendo or by the Ryujinx team. *The
Legend of Zelda* and *Breath of the Wild* are trademarks of Nintendo. See [DISCLAIMER.md](DISCLAIMER.md) and
[PRIVACY.md](PRIVACY.md).

We do not support or condone piracy. This project is only for people who own the game.
