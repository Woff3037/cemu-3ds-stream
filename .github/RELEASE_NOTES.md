The app plays Wii U games from a Linux PC on a New 3DS, with the TV picture on the top screen and the GamePad picture on the touch screen.

## New in this version

- **PC STATUS:** a new page in the menu that HOME opens during a game. It shows the PC's battery, temperatures, fans, the direct link and the open game.
- **Buttons for the PC on that page:** switch the status line, save power, let the PC wait three hours instead of one for a closed 3DS, or send it to sleep. Only a paired 3DS can use them.
- **Long breaks:** after the first hour, the PC sleeps and wakes up every five minutes to look for the 3DS. That goes on for eight hours, but not below 20% battery. The app waits long enough for that when you open the 3DS again. Over the direct link, switch on **Do not ask for the password** in the window on the PC, or the hotspot can't come back after sleeping.
- **Several PCs in the same room:** each newly set up PC gives its hotspot its own name, like Cemu3DS-7K2P, and the app knows all of them. A PC that is set up already keeps its name and password. The hotspot also looks for a quiet channel.
- **Wi-Fi mode:** a list in the window on the PC, which replaces **Keep this PC on 2.4 GHz**. It says what the PC's own Wi-Fi does while the direct link is on: **2.4 + 5 GHz** (nothing changes), **2.4 GHz**, or **Off**, where the Wi-Fi card only serves the 3DS and the PC has no internet over Wi-Fi.
- **Fixed:** the app could crash with "An exception occurred" when you connected again after the Wi-Fi was gone during a game.
- **Fixed:** the app could get stuck at "Connecting to" after the PC's hotspot had started again, for example after the PC slept. It now notices that the PC does not answer, and joins again.
- **Fixed:** the direct link often did not start while the PC was on 5 GHz Wi-Fi ("The Wi-Fi card refused the access point").

**Update the PC's part, too:** run `git pull` in its folder. All of this needs both. If the direct link works without your password, it asks for it once more after the update.

## Install

You need a **New** 3DS, New 3DS XL or New 2DS XL with custom firmware. In FBI, choose **Remote Install** and **Scan QR Code**, and scan this:

<img src="https://raw.githubusercontent.com/Woff3037/cemu-3ds-stream/main/3ds/res/install_qr.png" width="294" alt="QR code that installs the newest release">

The code always leads to the newest release. You can also copy `cemu-3ds-stream.cia` to the SD card and install it from there.

The PC needs setting up too: see the [README](https://github.com/Woff3037/cemu-3ds-stream#set-up-the-pc).

## Good to know

- **This project is AI-generated. Use it at your own risk.** It was tried on one PC and one New 3DS XL.
- It is based on [Moonlight-N3DS](https://github.com/zoeyjodon/moonlight-N3DS) by zoeyjodon, and has the same licence (GPL v3).
- [Tell us](https://github.com/Woff3037/cemu-3ds-stream/issues/new/choose) what works and what doesn't.
