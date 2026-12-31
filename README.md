# ps5-cec2pad

Use your TV remote via HDMI-CEC as a virtual DualSense controller on your jailbroken PS5! Control the PS5 menus, navigate and launch apps and games without needing your physical controller. Perfect for simple homebrew apps and media playback while keeping your DualSense switched off to save battery.

> ⚠️ ONLY TESTED IN FIRMWARE 14.40 BUT SHOULD WORK FOR OTHER VERSIONS UP TO 14.42

![cec2pad web panel](imgs/screenshot.png)


## Features

- **Works out of the box** — Arrows = D-pad, OK = Cross, Back = Circle, Menu = Options, Hold OK = PS button.
- **Remap your TV remote buttons to any controller button** — Open the web panel, go to **Advanced**, click any controller button (e.g. Cross, Circle, Share, L1, R1, Touchpad, PS), then press a button on your TV remote to assign it. Any remote button can be assigned, and your setup is saved automatically.
- **Web panel** at `http://<your-PS5-IP>:8420`
- **Automatic handoff** — If you turn on a real DualSense, the virtual controller steps aside. Turn the DualSense off and your TV remote takes over again.
- **No double presses** in the PS5 Home Screen and PS menu.
- **Clean stop** — Stop it from the web panel, or create `/data/cec2pad/stop`.

[![Buy Me A Coffee](https://img.shields.io/badge/Buy%20Me%20a%20Coffee-ffdd00?style=for-the-badge&logo=buy-me-a-coffee&logoColor=black)](https://buymeacoffee.com/nikkon)

## Build

You need `git`, `make` and LLVM 18.

```bash
# macOS
brew install llvm@18
export LLVM_CONFIG=$(brew --prefix llvm@18)/bin/llvm-config

# Linux
sudo apt-get install clang-18 lld-18 llvm-18

scripts/fetch-sdk.sh
export PS5_PAYLOAD_SDK=$PWD/.sdk
make          # builds build/cec2pad_v0.3.elf
make test     # runs tests (no SDK needed)
```

## Load

Send `build/cec2pad_v0.3.elf` with your payload manager (e.g. `pldmgr`), or with any ELF loader on port `9021`:

```bash
python3 -c 'import socket,sys; s=socket.create_connection((sys.argv[1],9021),10); s.sendall(open(sys.argv[2],"rb").read()); s.close()' <PS5-IP> build/cec2pad_v0.3.elf
```

Keep the filename `cec2pad_v0.3.elf` — payload managers read the name and version from it.

After loading, a notification on the PS5 shows the web panel address: `http://<PS5-IP>:8420`

Start it from the Home Screen.

## ⚠️ Risks

- Tested only on 14.40, with one console and TV.
- A crash/panic is possible. Save your game first. Reboot to recover.
- The web panel has no password and is open on your local network while running. Set `web=0` in `/data/cec2pad/cec2pad.conf` to turn it off.

## Docs

More details, settings and how it works: [docs/HOW_IT_WORKS.md](docs/HOW_IT_WORKS.md)

## Credits

- [PS5_DevLoop](https://github.com/griches/PS5_DevLoop) — virtual pad, credentials and klog handling.
- [ps5-payload-sdk](https://github.com/ps5-payload-dev/sdk) & [elfldr](https://github.com/ps5-payload-dev/elfldr) — toolchain and notifications.
- [PS5 SDL](https://github.com/ps5-payload-dev/SDL) — remote port, layout and key codes.
- [PoorDS4](https://github.com/ItsBlurf/PoorDS4) — Home Screen / PS menu detection.
- [Jelly5](https://github.com/02dnot/Jelly5/pull/8) & [PS5LM](https://github.com/cobanov/PS5LM/pull/118) — remote references.

Not affiliated with Sony Interactive Entertainment.

## License

GPL-3.0-or-later. See [LICENSE](LICENSE).
