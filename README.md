<img src="art/logo.png" width="480" alt="BloodyMirror">

# BloodyMirror

See and control your other PC, or this one from a browser. Written in [Blood](https://blood-lang.org).

Download `BloodyMirror-Setup.exe` from the [latest release](https://github.com/Hachikoi-Marine/BloodyMirror/releases/latest) and install it on both PCs (Windows 10 or 11, 64-bit). Then:

1. **On the PC you control from:** choose **This is my main PC**, enter a name, click **Make one** for a password (or type your own) and click **Turn on**. If it says that Windows Firewall is keeping other devices out, click **Let them in**.
2. **On the other PC:** choose **Join my main PC**, enter the same name and password and click **Connect**.
3. **Back on the main PC:** the other PC appears in the list. Click **Open**.

**From a browser or phone:** open the address shown on the main PC and log in with the same name and password. You can control the main PC there as well as every PC that joined. Turn off **Let this PC be seen and controlled too** if you don't want the main PC in the list. On a phone: tap to click, hold to right-click, drag with one finger, scroll with two.

Closing the window closes BloodyMirror completely, after asking, and disconnects everything. To have it stay in the tray instead, turn on **Keep running when I close this window**.

Whoever sits at a watched PC gets a notification and sees who is watching. The tray menu has **Stop sharing this screen**.

## Linux

[`BloodyMirror-x86_64.AppImage`](https://github.com/Hachikoi-Marine/BloodyMirror/releases/latest) lets a Linux PC be seen and controlled from your main PC or a browser. The main PC itself has to run Windows for now; to look at other PCs from Linux, use the web app.

1. Make it executable (`chmod +x BloodyMirror-x86_64.AppImage`) and open it.
2. Enter the name and password from the main PC and click **Connect**. If it isn't found by itself, type the main PC's address too.
3. On Wayland your desktop asks which screens to share. Pick them and allow remote control. The desktop decides whether it asks again next time.

If it says that your desktop doesn't offer screen sharing, see the [FAQ](#faq).

It works on Wayland desktops that offer screen sharing with remote control, such as KDE Plasma and GNOME, and on X11. Closing the window disconnects this PC, after asking. Turn on **Keep running when I close this window** to stay connected until you log out or click **Disconnect**. Without a window: `--join NAME [ADDRESS]`, `--status` and `--stop`.

Linux has no lock for saved passwords that every desktop shares, so the key made from the password is in `~/.config/bloodymirror/settings.json`, readable only by your account.

## FAQ

### Linux: "This desktop doesn't offer screen sharing"

On Wayland, programs have to ask the desktop for the screen through a service called `xdg-desktop-portal`, which needs a second package made for your desktop.

1. Install both. On Arch or CachyOS with KDE Plasma:
   ```bash
   sudo pacman -S --needed xdg-desktop-portal xdg-desktop-portal-kde
   ```
   On GNOME, use `xdg-desktop-portal-gnome` instead of the last one.
2. Ask the service whether it offers screen sharing:
   ```bash
   busctl --user get-property org.freedesktop.portal.Desktop /org/freedesktop/portal/desktop org.freedesktop.portal.ScreenCast version
   ```
   A number above 0, such as `u 5`, means yes. `u 0` or an error means no, even if the packages are installed. That can happen when the service started before the desktop's part of it.
3. If it says no, restart both parts in this order, then ask again. This is for KDE Plasma; on other desktops, log out and back in. It interrupts any other screen sharing that is going on.
   ```bash
   systemctl --user restart plasma-xdg-desktop-portal-kde && sleep 2 && systemctl --user restart xdg-desktop-portal
   ```
4. In BloodyMirror on that PC, click **Disconnect**, then **Connect**. Pick the screens and allow remote control when your desktop asks.

Still nothing? Open an issue with the output of these:

```bash
echo $XDG_CURRENT_DESKTOP $XDG_SESSION_TYPE
```
```bash
systemctl --user --no-pager status xdg-desktop-portal pipewire
```

### It says that the other PC isn't sharing its screen yet

Version 0.1.1 and older say "Locked, or an administrator prompt is open" instead. The other PC runs Linux and hasn't shared its screen. Look at the line under the buttons in BloodyMirror on that PC. If your desktop is asking which screens to share, answer it. If sharing was refused, click **Connect** to be asked again. If screen sharing isn't offered, see above.

If the other PC runs Windows, it is locked or showing a "Do you want to allow" prompt. A program that is already running as administrator doesn't cause this.

### My phone or other PC can't connect

- On the main PC, click **Let them in** if BloodyMirror says that Windows Firewall is keeping other devices out.
- Type the main PC's address on the other PC. The main PC shows it, for example `192.168.1.20`. Finding it automatically doesn't work on every network.
- Wi-Fi at 2.4 GHz and 5 GHz can reach each other when both come from the same router. A guest network usually can't reach the rest.

### "Your screen is being watched"

That is normal. Somebody who logged in with your name and password has that PC open.

## Good to know

- **Away from home:** the other PC has to be able to reach the main PC. Forward TCP port 47600 on the main PC's router to the main PC, then enter your public address on the other PC. **Let them in** only opens the firewall for your local network, so for this you also have to set the BloodyMirror rule's remote address to **Any** in Windows Firewall. A VPN is safer.
- Windows doesn't let normal programs see or click administrator windows, the lock screen or the "Do you want to allow" prompt.
- In the native window, Alt+Tab and the Windows key stay on your own PC. In a browser they reach the other PC only in full screen, in Chrome or Edge, on `http://localhost` or an `https` address.
- One viewer per PC. A second one takes over from the first.
- No sound, clipboard or file transfer.
- It never starts with Windows. After a restart, open BloodyMirror on that PC before you can reach it.
- **Updates:** BloodyMirror asks GitHub for the newest release every hour and when you open its window. Nothing is installed until you click **Update**. Keep both PCs on the same version. The Linux version doesn't update itself: download the new AppImage.

## Security

- The password is never sent or saved. Both sides prove that they know it with CPace over X25519, so someone listening in can't try passwords against what they recorded, and a fake main PC is noticed. Everything after that is ChaCha20-Poly1305, with new keys for each connection.
- Five wrong tries from one address mean a minute's wait.
- What is saved is a key made from the password, readable only by your Windows account.
- Blood's own cryptography is new and nobody has audited it. The results here match separate implementations, but that isn't an audit.
- The web page itself arrives over plain `http`. The login and everything after it is encrypted, but someone who can change traffic on your network could change the page. Use the web app on networks you trust, or put `https` in front of it.

## Build

`pwsh -File build.ps1` checks, tests and builds. It needs Blood 0.0.22, LLVM and the Visual Studio C++ tools.

`tools/install-test.ps1 -Exe BloodyMirror-Setup.exe -Out <new folder>` installs, updates and removes it for real, in a folder of its own.

`python tools/tunnel-test.py --exe BloodyMirror-Setup.exe --out <new folder>` runs two copies on this PC and checks login, pictures, control and the limits on guessing.

`linux/build.sh` and `linux/appimage.sh` make the Linux version. `.github/workflows/linux.yml` shows what they need, and tries the result on X11 and on KDE Plasma.

| File | What it does |
|---|---|
| `app/about.blood` | name, version, publisher and release address |
| `app/window.blood` | the window |
| `app/settings.blood` | the settings file |
| `app/secure.blood` | the login and encryption |
| `app/wire.blood`, `app/net.c` | messages, connecting, finding the main PC |
| `app/hub.blood` | the main PC's side: logins, the web server, passing messages on |
| `app/share.blood`, `app/screen.c` | taking pictures of the screen, mouse and keyboard |
| `app/view.blood` | the window that shows the other PC |
| `web/index.html` | the web app; its crypto has to match `app/secure.blood` |
| `linux/` | the Linux version: its own window, screen capture and input; the login and sharing code comes from `app/` |
| `app/engine.blood` | the background copy and tray icon; starts the hub and sharing copies |
| `app/install.blood`, `app/shortcut.c` | installing, removing |
| `app/update.blood`, `app/download.c` | finding and installing new releases |
| `pkg/` | Blood's own UI library, v0.0.22 (MIT), with one line changed in `pkg/ui/win/shell_win.c` to show the icon |

## Release

1. Raise `VERSION` in `app/about.blood`, then build and test.
2. Publish a GitHub release tagged like `v0.1.0`, with `BloodyMirror-Setup.exe` attached under exactly that name, and the `BloodyMirror-x86_64.AppImage` that GitHub built and tested from the same commit.

## License

Source-available under the [MIT + No Capture License (MITNC-1.1)](LICENSE). The Blood parts keep their own MIT license; see [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).
