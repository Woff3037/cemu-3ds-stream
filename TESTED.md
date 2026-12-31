# Tested devices

This list only has what somebody really tried. So far that is one 3DS and one PC, so a device that is missing here may work just as well. [Tell us about yours](#add-your-device).

## 3DS consoles

| Console | Result | Connected through | Last tried |
|---|---|---|---|
| New 3DS XL with custom firmware | Works: both screens, buttons, touch, motion controls, sound and microphone | Direct link and home Wi-Fi | December 2026 |

The microphone was only tried over the direct link.

**Should work, but nobody has tried it:** New 3DS and New 2DS XL. They have the same video decoder and buttons as the New 3DS XL.

**Not supported:** the older 3DS, 3DS XL and 2DS. They lack the video decoder and the extra buttons.

## PCs

| Part | Tried with | Result |
|---|---|---|
| Processor | AMD Ryzen AI 9 HX 370, in a laptop | Works |
| Graphics, AMD | Radeon 890M | Works |
| Graphics, NVIDIA | GeForce RTX 5070 Laptop, driver 620.85 | Works in a short test on the PC: the start of a game arrived at a steady 60 frames per second. Not tried on a 3DS yet |
| Graphics, both at once | The game on the NVIDIA card, the video on the AMD one | Works in a short test on the PC, only with the test picture |
| Wi-Fi for the direct link | Qualcomm FastConnect 7800 (WCN785x, driver `ath12k`) | Works. The hotspot went silent once, while the PC itself used 5 GHz Wi-Fi. It is gone after the PC sleeps, and comes back within about 8 seconds if the direct link does not ask for a password. The first connection after that can be dead, so the app joins again. [What to do then](README.md#if-something-goes-wrong) |
| System | Fedora 45 Workstation, GNOME 51, Linux 7.4 | Works |
| Programs | Cemu 2.6 (Flatpak), Sunshine 2026.914, labwc 0.20 | Works |

**Nobody has tried it:** Intel graphics, other Wi-Fi cards, other Linux distributions and other desktops.

[How to choose the graphics card](README.md#settings), if you have two.

**Doesn't work:** Windows and macOS.

## Phones, for playing away from home

`phone/relay.py` was tried once, in December 2026, with an Android phone on mobile data and a New 3DS XL.

- **Works:** the stream arrived. With the smaller stream that the app now uses through a phone, the delay between PC and phone, there and back, was mostly 0.13 to 0.24 seconds. With the normal one, it was over 2 seconds.
- **Problem:** one stream broke off after about three minutes, and we don't know why.

## Add your device

[Open an issue](https://github.com/Woff3037/cemu-3ds-stream/issues/new/choose) or send a pull request that adds a line here. It helps just as much to know what does **not** work. Please tell us:

- your 3DS model, and how it was connected: direct link, your own Wi-Fi or a phone
- your graphics card, Linux distribution and desktop
- your Wi-Fi card, if you tried the direct link: `lspci | grep -i network` shows it (for a USB stick, use `lsusb`)
- the versions of Cemu and Sunshine
- what worked and what didn't
