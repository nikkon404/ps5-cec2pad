# How `ps5-cec2pad` Works

## Architecture

`cec2pad` is a single-threaded background PS5 payload (~130 KB of code/data) that bridges HDMI-CEC TV remote input to a virtual DualSense controller.

1. **Reading the TV remote (`src/common/pads.c`, `src/common/pad_api.h`)**
   - Opens the console's HDMI-CEC remote port via `scePadOpen(0xff, 16, 0, NULL)` (falling back to `scePadGetHandle` if already open).
   - Reads 120-byte pad samples: arrow keys arrive as standard D-pad bits; other remote buttons (OK `13`, Back `15`, Menu `18`, Play `22`, Rewind `23`, Forward `24`, Stop `25`, Pause `26`, and any other code `1..255`) arrive at byte offset `0x6c`, plus any non-flag button bits.

2. **Virtual DualSense (`src/bridge/vpad.c`)**
   - Creates a virtual controller with `scePadVirtualDeviceAddDevice`, binds it to the foreground user with `sceMbusBindDeviceWithUserId`, feeds controller state every 8 ms (~120 Hz) via `scePadVirtualDeviceInsertData`, and removes it cleanly with `scePadVirtualDeviceDeleteDevice` on exit or when a real controller connects.
   - Creating a virtual pad raises the system *"Who's using this controller?"* dialog; the bridge automatically dismisses it with a single Circle press after 1.5 s (disable with `dismiss_prompt=0`).

3. **Real Controller Detection (`src/common/klog_reader.c`, `src/common/controllers.c`)**
   - `cec2pad` **never** disconnects a real DualSense.
   - Because `scePadOpen(user, 0, 0)` fails from a background payload on 14.40, `cec2pad` monitors the kernel log (`127.0.0.1:3232` if a klog server is running, otherwise `/dev/klog`) for `[CIM]` controller tables and `DEVICE_ADDED` / `DEVICE_REMOVED` events.
   - While any real controller is connected (including a newly connecting one that hasn't been assigned a user yet), the virtual pad is removed and nothing is injected. Once the real controller is turned off, the virtual pad is recreated automatically.
   - The log only prints a table when something changes. If it has been silent since the start (for example, the console was turned on with the TV remote), `cec2pad` adds the virtual pad with no button held, which makes the console print one. If that table lists a real controller, the virtual pad is removed again.

4. **Home Screen & PS Menu Handling (`src/bridge/front.c`)**
   - The PS5 handles HDMI-CEC natively on the Home Screen and in the PS menu, without setting the `intercepted` bit (`0x80000000`).
   - To avoid doubled presses, `cec2pad` polls `SceShellCoreUtilAppFocus` and `SceShellCoreUtilPowerControl` (bit `0x04000000`, adapted from PoorDS4) to detect when `SceShellUI` or the PS menu is in front. When it is, native keys (arrows, OK, Back, Menu) are left to the console while long-press OK → PS and extra mapped keys still work.

5. **Held Keys & Debouncing (`src/mapping.c`)**
   - TV remotes emit short ~70 ms pulses with a ~200 ms initial gap and ~95 ms repeat gaps when held.
   - `mapping.c` bridges repeat gaps into smooth holds, filters out the accidental second pulse on slightly long arrow taps (`first_repeat_ms`), stretches ultra-short taps (`min_hold_ms`), and releases stuck keys (`max_hold_ms`).

6. **Web Panel (`src/bridge/web.c`, `src/panel.c`, `src/bridge/panel.html`)**
   - Runs a non-blocking HTTP server on port `8420` inside the same loop (no extra threads).
   - Restricts access to LAN IP addresses, requires a numeric `Host` header, and requires `X-Cec2pad: 1` on `POST` requests to block cross-site requests.
   - Custom mappings are saved to `/data/cec2pad/custom.conf`.

## Configuration

Optional settings can be placed in `/data/cec2pad/cec2pad.conf` (loaded at startup):

```ini
code.45=cross          # map remote key code to a pad button (or none)
bit.25=l1              # map a raw button bit by index (0..30)
arrow.up=up            # remap one of the four arrows
release_ms=120         # arrows: gaps shorter than this count as one hold
first_repeat_ms=268    # arrows: suppress accidental 2nd pulse on brief holds (0 = off)
repeat_ms=230          # non-arrow keys: repeat-gap bridge
long_ok=ps             # action for holding OK (or none)
long_ok_ms=800         # hold duration for long_ok
min_hold_ms=50         # minimum button press duration
max_hold_ms=15000      # safety release for lost key-up (0 = never)
forward_intercepted=0  # 1 = forward input even if the system flagged it intercepted
dismiss_prompt=1       # 0 = do not press Circle after creating the virtual pad
quiet_in_menus=1       # 0 = inject even on the Home Screen and PS menu
web=1                  # 0 = disable the web panel
web_port=8420          # web panel port
```

Valid pad button names: `up down left right cross circle square triangle share options l1 r1 l2 r2 l3 r3 touchpad ps none`.

## Firmware 14.40 & SDK Notes

- **Pinned SDK:** `ps5-payload-dev/sdk` release v0.50 predates firmware 14.40 support (`crt/kernel.c` returns `-ENOSYS` before `main()`). `scripts/fetch-sdk.sh` pins commit `ca939c8d983a` which includes 14.40 support.
- **Verified on 14.40:** remote reading in foreground apps (e.g. Stremio), virtual DualSense creation/binding/removal, long-press OK → PS, real DualSense reconnect handoff, and single-press Home Screen / PS menu behavior.
- **Logs & lock:** logs are written to `/data/cec2pad/bridge-NNN.log`. Only one instance can run at a time (`/data/cec2pad/lock`). Creating `/data/cec2pad/stop` (or clicking **Stop cec2pad** in the web panel) cleanly removes the virtual pad and exits.
