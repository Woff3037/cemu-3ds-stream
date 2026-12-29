The app plays Wii U games from a Linux PC on a New 3DS, with the TV picture on the top screen and the GamePad picture on the touch screen.

## New in this version

- **Close the 3DS to take a break:** it goes to sleep, and the PC pauses the game. Open it again, and the app connects by itself and goes on where you were, which can take a few seconds.
- **The PC also pauses the game** while you look at the list of games or when the connection is lost. That saves power.
- **The PC waits an hour for a closed 3DS** before it goes to sleep. Before, it was only 15 minutes.
- **A status line on the 3DS,** below the GamePad picture, shows the PC's battery, its hottest part, the quality of the direct link and the time. Switch it on in the PC's window.
- **Warnings when the PC's battery runs low.** At 5%, the PC goes to sleep and keeps the open game in memory.
- **Playing with the laptop's lid closed** is safer: the 3DS shows a warning when the PC gets hot, and a PC that gets too hot goes to sleep. With `asusctl`, it also tries out whether the fans help, and rests them if they don't. It can't measure the battery or the case, so don't leave it in a bag unattended.
- **Playing away from home through an Android phone** now uses a smaller stream by itself. This needs the new `phone/relay.py`, which also finds the hotspot on Android 11 and newer. [How to set it up](https://github.com/Woff3037/cemu-3ds-stream#other-ways-to-connect)
- **`fps`, `bitrate` and `packetsize` are remembered separately for each address.** They start with the normal values once, so change them again if you had your own.
- **The PC says which programs are missing** and how to install them, instead of starting without sound. Games could freeze that way.
- **Close the game from the 3DS:** a new entry below the list of games closes it on the PC, which saves power.
- **Close the app** from its main menu.
- **Closing the app right after a game** could hang. Now HOME waits a few seconds until the video chip is done.

**Update the PC's part, too:** run `git pull` in its folder. Most of this needs both.

## Install

You need a **New** 3DS, New 3DS XL or New 2DS XL with custom firmware. In FBI, choose **Remote Install** and **Scan QR Code**, and scan this:

<img src="https://raw.githubusercontent.com/Woff3037/cemu-3ds-stream/main/3ds/res/install_qr.png" width="294" alt="QR code that installs the newest release">

The code always leads to the newest release. You can also copy `cemu-3ds-stream.cia` to the SD card and install it from there.

The PC needs setting up too: see the [README](https://github.com/Woff3037/cemu-3ds-stream#set-up-the-pc).

## Good to know

- **This project is AI-generated. Use it at your own risk.** It was tried on one PC and one New 3DS XL.
- It is based on [Moonlight-N3DS](https://github.com/zoeyjodon/moonlight-N3DS) by zoeyjodon, and has the same licence (GPL v3).
- [Tell us](https://github.com/Woff3037/cemu-3ds-stream/issues/new/choose) what works and what doesn't.
