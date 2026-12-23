# Privacy

This describes what the launcher, the mod and the co-op server do with your information. It is based on the source code.

**In short:** there is no account, no advertising, and no analytics or tracking in this project. The makers don't run a
server and don't receive anything about you, unless you post it in an issue yourself. Your friend and the websites the
launcher downloads from can see some things, listed below.

## What the launcher connects to

| Where | Why | When |
| --- | --- | --- |
| `api.github.com`, `github.com` | Check for a new version, and download it | Checks at every start; downloads if you need the mod or say yes to an update |
| `raw.githubusercontent.com` | Screenshots shown in the launcher, from the original project | Once, then kept on your PC |
| `python.org`, `files.pythonhosted.org` | Python and two packages the mod needs | When installing |
| `git.ryujinx.app` | Check for a newer Ryujinx, and download it | Checks at start; downloads after you say yes |

As with any website, these services see your IP address. They also see the launcher's name and version. They have their
own privacy policies. The launcher doesn't send them your player name, password, saves or logs.

Ryujinx, Eden, Windows and your VPN are separate programs with their own connections and policies.

## What your friend can see

The host's PC runs the server, and the two PCs talk directly to each other.

- **The host can see the friend's IP address**, and it is written to the server log on the host's PC. With a VPN this
  is the VPN address.
- **The friend needs the host's address** to connect.
- You see each other's player name, position, equipment, hearts, actions and game progress. The host's PC stores the
  shared progress.

The mod does not encrypt this traffic itself. A VPN may do that for you. Other people in the same network can reach the
server while you play, so use a password and only let in people you trust.

## The game password

The password is not sent over the network in readable form. It is stored **as plain text on your own PC**, in the
launcher's settings and the mod's settings file, so don't use a password you use anywhere else.

## What is stored on your PC

- `%LOCALAPPDATA%\BotwCoop`: settings (with your player name, the password and the host's address), logs, shared
  progress, Python, and files made from your own game.
- The mod folder and the co-op save, in your emulator's data folder.

## Logs

Logs stay on your PC. **Logs to send** only makes a zip file on your desktop, and you decide whether to share it. The
launcher shortens IPv4 addresses, replaces your Windows user folder and leaves out the password. The logs can still
contain player names or something we didn't think of, so look through them first. GitHub issues are public.

## Deleting it

Click **Uninstall** in the launcher, then delete the launcher and `%LOCALAPPDATA%\BotwCoop`. On the host's PC that
folder also contains the shared co-op progress.

## Questions

Open an [issue](https://github.com/wesssaa/botw-switch-coop/issues), and leave personal information out of it.
