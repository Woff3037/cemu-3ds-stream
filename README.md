<p align="center">
  <img src="3ds/res/banner_cemu.png" width="384" alt="Cemu 3DS Stream">
</p>

# Cemu 3DS Stream

[![Build](https://github.com/Woff3037/cemu-3ds-stream/actions/workflows/build-cia.yml/badge.svg)](https://github.com/Woff3037/cemu-3ds-stream/actions/workflows/build-cia.yml)

Play your Wii U games on a New Nintendo 3DS, streamed from a Linux PC that runs the emulator [Cemu](https://cemu.info). The TV picture is on the top screen, and the GamePad picture is on the touch screen. The 3DS works as the GamePad, with buttons, touch, motion controls and sound.

This is a modified version of [Moonlight-N3DS](https://github.com/zoeyjodon/moonlight-N3DS) by zoeyjodon, changed since December 2026. It is an unofficial hobby project with no connection to Nintendo, Cemu, Sunshine or Moonlight. It contains no games, keys or firmware.

> [!CAUTION]
> **This project is AI-generated. Use it at your own risk.**
>
> An AI (Claude) wrote everything that this project adds to Moonlight-N3DS. One person directed it and tried most of the result, on one PC and one New 3DS XL. Expect mistakes, and don't assume that a human has checked every line. There is no warranty.
>
> The app needs custom firmware on your 3DS, and installing that wrongly can make the console unusable. The hotspot script runs with admin rights on your PC, and changes network and firewall settings until you stop it or restart. Read the scripts before you run them, and back up your saves.

**We are open to suggestions and commits.** [Here is how](#suggestions-and-commits).

## What works

| Feature | Tried on |
|---|---|
| Both screens, buttons, touch, motion controls and sound | A real New 3DS XL |
| Direct link: the 3DS connects straight to a hotspot on the PC, with no router in between | A real New 3DS XL |
| Choosing and switching games on the 3DS | A real New 3DS XL |
| Typing on Cemu's pop-up keyboard by touch | A real New 3DS XL |
| Microphone, for games where you blow or talk | A real New 3DS XL |
| **PC STATUS**, the page about the PC on the 3DS | A real New 3DS XL |
| A PC that sleeps and wakes up during long breaks | Tried once for two hours: the PC slept ten times and brought the direct link back each time, and the 3DS connected again by itself |
| Playing away from home through an Android phone | Tried once with a real New 3DS XL: the stream arrived, with a noticeable delay |

The [list of tested devices](TESTED.md) has the details. If you try another 3DS or PC, please tell us how it went.

## What you need

- **A New 3DS, New 3DS XL or New 2DS XL** with [custom firmware](https://3ds.hacks.guide/). Older models lack the video decoder and the extra buttons that this app relies on.
- **A Linux PC,** with Wi-Fi for the direct link. It was only tried on [one PC](TESTED.md#pcs), with Fedora 45 and GNOME. AMD graphics work. NVIDIA graphics worked in a test on the PC, but nobody has played that way on a 3DS yet. Intel graphics should work too. Windows and macOS don't work.
- **Wii U games that you copied (dumped) from your own console or discs.**

## Set up the PC

1. **Install the programs.** On Fedora:

   ```bash
   sudo dnf copr enable lizardbyte/stable
   sudo dnf install git Sunshine labwc wlr-randr python3-gobject libadwaita pulseaudio-utils curl iw wpa_supplicant dnsmasq nftables psmisc
   flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
   flatpak install --user flathub info.cemu.Cemu
   ```

   With AMD graphics, also install `mesa-va-drivers-freeworld` from [RPM Fusion](https://rpmfusion.org/Howto/Multimedia). Fedora's own driver can't encode the video.

   On other distributions, install the same programs. You also need PipeWire, WirePlumber, pipewire-pulse, NetworkManager, polkit and Python 3, which Fedora already has. Cemu has to be the Flatpak, installed for your user (`--user`).

2. **Restart the PC once,** so that Sunshine is allowed to create virtual controllers.

3. **Download this project and add its icon:**

   ```bash
   git clone https://github.com/Woff3037/cemu-3ds-stream.git
   cd cemu-3ds-stream
   host/desktop.sh install
   ```

   **Cemu 3DS Stream** is now among your apps. Keep the folder where it is, because the icon points to it.

4. **Add your games** to `~/Games/roms/wiiu`, or to a folder that is set in Cemu under Options, General settings, Game Paths. Check first that a game starts in Cemu itself.

5. **Check your settings in Cemu,** then close it. This project uses the same Cemu, with your saves and settings.

   - In the Options menu, switch on **Separate GamePad view**. Without it, the touch screen stays empty.
   - If you have chosen a sound output under Options, General settings, Audio, set it to **Default Device**. Otherwise the 3DS stays silent.
   - If you have already set up controller 1, the 3DS's buttons do nothing. Rename `~/.var/app/info.cemu.Cemu/config/Cemu/controllerProfiles/controller0.xml`, and the next start makes one for the 3DS. To use your own controller again, put your old file back.

   Saves and settings from another kind of Cemu, such as an AppImage, are not used.

## Put the app on the 3DS

You install it with FBI, the usual installer app on a 3DS with custom firmware. Connect the 3DS to the internet, open FBI, choose **Remote Install** and **Scan QR Code**, and scan this:

<img src="3ds/res/install_qr.png" width="294" alt="QR code that installs the newest release">

The code always leads to the newest release. To update the app, scan it again.

You can also download `cemu-3ds-stream.cia` from the [releases](https://github.com/Woff3037/cemu-3ds-stream/releases/latest), copy it to the 3DS's SD card and install it from there, or [build it yourself](#build-the-app-yourself).

## First start

1. Click **Cemu 3DS Stream** on the PC, and switch on **Direct link** in its window. It asks for your password, opens a hotspot and shows its name, like **Cemu3DS-7K2P**, and its password. Each PC has its own name, so several people can play in the same room.
2. On the 3DS, open System Settings, Internet Settings, Connection Settings, and add a new connection. Pick that name and enter the password.
3. Open the app on the 3DS, choose **direct link**, then **pair**. It shows a PIN with four digits.
4. On the PC, open <https://localhost:47990>. This is the page of Sunshine, the program that streams the picture. The browser warns you, because Sunshine made the certificate itself. The first time, Sunshine asks you to create a login and then to sign in with it. Open **PIN**, enter the four digits and any name for the device, and click **Send**.
5. On the 3DS, choose **direct link** again and pick a game.

After that, it only takes the icon and the **Direct link** switch on the PC, and **direct link** on the 3DS. The order doesn't matter, because the app waits about two minutes for the hotspot. You can also play [without the direct link](#other-ways-to-connect).

## Playing

- **Buttons** are the same as on the GamePad. START is +, and SELECT is −.
- **HOME** opens a menu on the touch screen. **WII U** goes back to the game, **GAMES** leads to the list of games, and **GAMEPAD** has areas that press the sticks. **MICROPHONE** switches the microphone on and off, and **PC STATUS** shows how the PC is doing. Press HOME again for the 3DS's own HOME Menu.
- **The game pauses** while no 3DS shows it: when you look at the list, close the 3DS, or lose the connection. It stays open on the PC and goes on where it was. After you open the 3DS again, the app connects by itself, which can take a few seconds. Choosing another game closes it, and so does **close** below the list, which saves power on the PC. Save first. The PC stays awake for an hour meanwhile.
- **After that hour,** the PC goes to sleep if nobody uses it. A closed 3DS can't wake it, so its clock does: every five minutes, it looks for the 3DS for about 45 seconds. When you open the 3DS, connecting can take up to six minutes, or you wake the PC up yourself. After eight more hours, or below 20% battery, the PC sleeps until somebody wakes it. This needs GNOME, or a laptop with its lid closed in the lid mode. Over the direct link, also switch on **Do not ask for the password** in the window on the PC, because the hotspot has to start again after sleeping.
- **PC STATUS** shows the PC's battery, temperatures, fans, the direct link and the open game. Its buttons switch the status line and the PC's power saving mode, let the PC wait three hours instead of one for a closed 3DS, and send the PC to sleep. Only a paired 3DS can use this page.
- **Status line on the 3DS** is a switch in the PC's window. It shows the PC's battery, its hottest part, the quality of the direct link and the time below the GamePad picture.
- **When the PC's battery runs low,** the 3DS shows a warning at 20% and 10%. At 5%, the PC goes to sleep after a minute if a game is open, and keeps the game in memory. Save your game before that, and charge the PC soon.
- **New games** appear in the list by themselves while nobody is playing. If the list is already open on the 3DS, leave it with B and open it again.
- **On the PC,** you can close the window, and everything keeps running. Click the icon to get it back. A small icon in the top bar has the most important switches, too. GNOME only shows it with the extension [AppIndicator](https://extensions.gnome.org/extension/615/appindicator-support/). There you can stop everything, or turn the screen off and lock the PC while you play. The PC stays awake during a stream and for 15 minutes after it. Closing a laptop's lid puts it to sleep, unless you switch on **Stay awake with the lid closed** first. That counts once: after you open the lid again, it goes off. When a part of the PC gets hot (from 70 °C for the processor), the 3DS shows a warning above the game. If the PC gets too hot, it goes to sleep and keeps the game in memory. With `asusctl` on the PC, it also tries out whether the fans help, and rests them if they don't, as in a closed bag. It can't measure the heat of the battery or the case, so don't leave it in a bag unattended. Without the icon, use `host/lid.sh on`.

The scripts also work without the icon: `host/hotspot.sh start` and `host/cemu3ds.sh`, and `stop` for each.

## Other ways to connect

- **Your own Wi-Fi:** click the icon and leave the direct link off. The window shows the PC's address. Choose **new** in the app and enter it. The app remembers it, but your router may give the PC another address later. The PC's firewall has to allow the TCP ports 47984, 47989 and 48010, and the UDP ports 47998 to 48000. The microphone also needs the UDP port 48002, and is [off at first](#known-limits).
- **Away from home:** an Android phone can pass the stream on from its hotspot to your PC. It needs [Tailscale](https://tailscale.com), also on the PC, and [Termux](https://termux.dev).
  1. In Termux, run `pkg install python`, and then `curl -LO https://github.com/Woff3037/cemu-3ds-stream/raw/main/phone/relay.py`.
  2. Turn on Tailscale and the phone's hotspot, with 2.4 GHz and WPA2.
  3. Run `python relay.py` followed by the PC's Tailscale address. It shows an address for the 3DS.
  4. Connect the 3DS to the hotspot, choose **new** in the app and enter that address.

  The app then uses a smaller stream by itself, which took about 0.7 GB per hour. How quickly the game reacts depends on the phone's reception.

## Settings

- **On the 3DS:** choose **new**, enter the PC's address, then open **stream settings**. With the direct link, first choose **direct link**, press B in the list of games, and then choose **new** and enter `10.42.73.1`. `fps`, `bitrate` and `packetsize` are remembered separately for each address, with one entry for all phones. The other settings count everywhere. They are saved in `sd:/3ds/moonlight`, in the files that start with `cemu-3ds-stream`. With `wiiu_mode` off, the app shows other streams like regular Moonlight.
- **The Wi-Fi mode** is a list in the icon's window. It says what the PC's own Wi-Fi does while the direct link is on. The hotspot itself is always on 2.4 GHz, because the 3DS can't use anything else, and one Wi-Fi card has to do both jobs. If the 3DS loses the connection, try the other two. Without the icon, use `host/hotspot.sh own-wifi both`, `2.4ghz` or `off`.
  - **2.4 + 5 GHz**, as it is at first: the PC's own Wi-Fi stays as it is, also on 5 GHz.
  - **2.4 GHz:** the PC's own Wi-Fi leaves 5 GHz, so that the card needs only one channel. **This makes the PC's internet slower.**
  - **Off:** the card only serves the 3DS. **The PC then has no internet over Wi-Fi,** and neither has the 3DS. The PC connects again by itself when the direct link goes off.
- **The password question:** the direct link needs admin rights. Switch on **Do not ask for the password** in the icon's window, and the PC asks one last time, and once more after an update of `host/hotspot.sh`. This puts a protected copy of that script into `/usr/local/libexec`, and a rule into `/etc/polkit-1/rules.d` that lets you run it. **From then on, any program you run can switch the hotspot,** but do nothing else as admin. Switching it off removes both. Without the icon, use `host/hotspot.sh no-password on`, or `off`.
- **The microphone** has two switches, and both have to be on. One is on the 3DS: press HOME during a game and tap **MICROPHONE**. The other is in the icon's window on the PC, or `host/cemu3ds.sh microphone off`, or `on`. Both work at once, while you play. Even then, the 3DS only records while a game listens.
- **On the PC:** the icon doesn't use these variables. Set them when you start `host/desktop.sh`, which does the same as the icon, in a terminal. For example: `CEMU3DS_GAMES=/mnt/games host/desktop.sh`
  - `CEMU3DS_GAMES`: the folders with your games, separated by colons
  - `CEMU3DS_GPU`: the graphics card for the game, the hidden desktop and the video, such as `/dev/dri/renderD129`. It is remembered, also for the icon. At first it is `/dev/dri/renderD128`. `ls -l /dev/dri/by-path` and `lspci` show which card is which. A card that you chose in Cemu's own settings still counts for the game.

## Known limits

- **The microphone is only safe over the direct link.** Its sound is sent without encryption, and the direct link's password keeps other people out. On any other network, someone else could listen to you, or pretend to be your PC and get the sound. So it stays off there until you turn it on in both places, below a warning. On the 3DS it goes off again after each stream, and on the PC when you click **Stop**. Through the phone relay, it doesn't work at all.
- **Small text is hard to read,** because the GamePad's picture shrinks to 320x180.

## If something goes wrong

- **"Port 47989 is in use":** another Sunshine is running. Stop it with `systemctl --user stop app-dev.lizardbyte.app.Sunshine`.
- **The hotspot doesn't start:** your Wi-Fi card has to be able to run a hotspot next to its normal connection. In `iw list`, look for `managed` and `AP` in the same line under "valid interface combinations". If none of these combinations says `#channels <= 2` or more, connect the PC to a 2.4 GHz Wi-Fi first.
- **The 3DS loses the connection and can't come back:** the hotspot can go silent. This happened to us once, while the PC used 5 GHz Wi-Fi. The game stays open. Click the icon, and switch **Direct link** off and on again. Another time, the PC lost its own Wi-Fi for a moment, and that ended the stream after 47 minutes. If it happens again, try another [Wi-Fi mode](#settings).
- **The 3DS's connection test fails:** the hotspot only passes on internet that the PC gets over Wi-Fi. If your PC uses a network cable, connect it to your Wi-Fi, unplug the cable, and start the hotspot again.
- **Logs** are in `/run/user/<your user id>/cemu-3ds-stream/` (the files that end in `.out`) and in `~/.config/cemu-3ds-stream/sunshine.log`. They can contain network addresses and folder names, so read them before you post them.

## How it works

The PC runs Cemu on a hidden desktop, with the TV window above the GamePad window. [Sunshine](https://github.com/SunshineStream/Sunshine) streams this desktop as one small video, and the app splits it across the two screens of the 3DS. Buttons and motion arrive on the PC as a virtual PS5 controller. Touches arrive as a second controller, and `host/touch_bridge.py` passes them on to Cemu. Your own desktop, mouse and sound stay out of it.

## Build the app yourself

You need Docker or Podman. GitHub makes the releases in the same way:

```bash
git clone --recurse-submodules --shallow-submodules https://github.com/Woff3037/cemu-3ds-stream.git
cd cemu-3ds-stream
docker build --network=host -t moonlight-n3ds .
docker run --rm -v .:/moonlight-N3DS -w /moonlight-N3DS moonlight-n3ds:latest make
```

This makes `cemu-3ds-stream.cia` and `cemu-3ds-stream.3dsx`. If you have the folder already, open a terminal in it and run `git submodule update --init --recursive --depth 1` instead of the first two commands. With Podman, write `podman` instead of `docker`, and on Fedora also add `--security-opt label=disable` after `run`.

`tests/run.sh` checks the parts that need no 3DS. `host/testcard/build.sh` (needs Podman) makes a small Wii U program that shows both screens and everything the 3DS sends. To try the stream without a game, copy `host/testcard/build/testcard.rpx` to your games folder and pick it on the 3DS.

## Suggestions and commits

**We are open to suggestions and commits**, small ones too. [Open an issue](https://github.com/Woff3037/cemu-3ds-stream/issues) with your idea or problem, or send a pull request. The [contribution guide](.github/CONTRIBUTING.md) says what helps us most.

Please report problems with this project here, and not to the people behind Moonlight, Sunshine or Cemu.

## Credits and licence

- [Moonlight-N3DS](https://github.com/zoeyjodon/moonlight-N3DS) by zoeyjodon is the 3DS app that this one is built on.
- [Moonlight Embedded](https://github.com/moonlight-stream/moonlight-embedded) by Iwan Timmer and [moonlight-common-c](https://github.com/moonlight-stream/moonlight-common-c) are what Moonlight-N3DS is built on.
- [Cemu](https://github.com/cemu-project/Cemu), [Sunshine](https://github.com/SunshineStream/Sunshine) and [labwc](https://github.com/labwc/labwc) do the work on the PC.

Licensed under the [GNU General Public License, version 3](LICENSE).
