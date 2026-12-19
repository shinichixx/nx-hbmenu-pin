# Nintendo Switch Homebrew Menu PIN Lock

**Why this exists:** to stop kids playing around with homebrew on a modded Switch. On an
Atmosphère console, tapping Album opens the Homebrew Menu, which is a short step from file
managers, save editors and other tools that can break things. This puts a PIN in front of it.
The rest of the console stays as it is.

> [!WARNING]
> Only tested on my Nintendo Switch OLED. It has **not** been tested on the original
> Nintendo Switch or the Switch Lite. Use at your own risk.

<img src="docs/pin-screen.png" width="640" alt="PIN screen">

When you open Album (or hold R while starting a game), Atmosphère's homebrew loader always
loads `sd:/hbmenu.nro`. The PIN lock takes that spot, asks for a PIN, then loads the real
Homebrew Menu. Nothing on the console's internal storage (NAND) is touched.

- 4–8 digit PIN, entered with the D-pad/left stick + **A**, or the touchscreen
- **X** deletes a digit, **Y** clears, **B** or **+** closes Album
- Asks once per Album session: after unlocking, returning from a homebrew goes straight back
  to the Homebrew Menu. Closing Album (or the game used with R) locks it again.
- After 5 wrong PINs in a row the menu locks for 60 seconds (both configurable).
  Closing and reopening Album doesn't reset the count.
- Holding **R** while opening Album still opens the real Album, with no PIN.

## Credits

This project builds on the work of
[CodyG0228/switch-profile-pin](https://github.com/CodyG0228/switch-profile-pin), which adds a
PIN to Switch user profiles. Its approach and PIN screen were the starting point for this one.
Thank you, CodyG0228, for sharing it!

## Download

Get `hbmenu-pin.zip` from the latest [release](../../releases/latest). It contains
`hbmenu-pin.nro`, `config/hbmenu-pin/config.ini` and this README.

## Install

Do these steps **in this order** on a PC with the SD card:

1. **Move** your current `sd:/hbmenu.nro` into `sd:/config/hbmenu-pin/`
   so it becomes `sd:/config/hbmenu-pin/hbmenu.nro`.
2. Copy `config/hbmenu-pin/config.ini` from the zip to `sd:/config/hbmenu-pin/config.ini`
   and **change `pin =`** to your own PIN.
3. Copy `hbmenu-pin.nro` to the root of the SD card and **rename it to `hbmenu.nro`**.

The SD card should end up like this:

```
sd:/hbmenu.nro                          <- the PIN lock
sd:/config/hbmenu-pin/hbmenu.nro        <- the real Homebrew Menu
sd:/config/hbmenu-pin/config.ini        <- your PIN and settings
```

## Remove / revert

Nothing on the console itself is changed, so removing it only takes moving files back on the
SD card. On a PC:

1. Delete `sd:/hbmenu.nro` (that's the PIN lock).
2. Move `sd:/config/hbmenu-pin/hbmenu.nro` back to the root of the SD card, so it's
   `sd:/hbmenu.nro` again.
3. Optionally, delete the `sd:/config/hbmenu-pin/` folder to clear the config and the small
   unlock/lockout files the PIN lock keeps there.

Album then opens the Homebrew Menu straight away, like before.

If you lose the original `hbmenu.nro`, the Atmosphère release zip includes it at its root.

## After updating Atmosphère

Atmosphère's release zip contains a fresh `hbmenu.nro`, so extracting it overwrites the PIN
lock, which removes the lock. To keep the lock after an update, repeat
install steps 1 and 3 (the new Homebrew Menu replaces the old one in `config/hbmenu-pin/`).
Your config stays as it is.

## Settings (`config.ini`)

| Key | Default | Meaning |
|---|---|---|
| `pin` | — | 4 to 8 digits. Required: without a valid PIN the menu stays locked. |
| `real_hbmenu` | `sdmc:/config/hbmenu-pin/hbmenu.nro` | The menu to load after unlocking. Any hbmenu-style launcher works. |
| `remember_session` | `true` | `false` asks for the PIN every time the Homebrew Menu comes back. |
| `max_attempts` | `5` | Wrong PINs before a lockout. `0` turns lockout off. |
| `lockout_seconds` | `60` | Lockout length (5–3600). |

If you forget the PIN, read it from `config.ini` on a PC.

## Limits

This is a deterrent for kids, not real security. Anyone who can take the SD card out and
put it in a PC, or boot stock firmware, can get around it. It doesn't cover Tesla overlays
or background sysmodules you may have installed. Those don't go through the Homebrew Menu.

## How it works

- Unlock memory: the Switch kernel gives each process its own random value
  (`svcGetInfo(RandomEntropy)`). After a correct PIN, that value is saved in
  `config/hbmenu-pin/session.bin`. Every time the Homebrew Menu would reload in the same
  Album process the values match, so it loads at once. A new Album process has a different
  value, so it asks again.
- The real Homebrew Menu is loaded with `envSetNextLoad()`, the same way it launches homebrew.
- Closing Album uses `__nx_applet_exit_mode = 1`, the same thing hbmenu does to close
  properly from its error screen.

## Building

GitHub Actions builds it on every push to `main` (see `.github/workflows/build.yml`) and
publishes a release with `hbmenu-pin.zip`.

Locally, with devkitPro (`switch-dev`, `switch-freetype`):

```
make
```

`tools/host_test.cpp` runs the PIN/lockout/session logic and renders the screens to images on
a PC (needs g++ and FreeType):

```
g++ -std=gnu++17 -Isource tools/host_test.cpp source/gate.cpp source/ui.cpp $(pkg-config --cflags --libs freetype2) -o host_test
./host_test /tmp/out /path/to/font.ttf
```
