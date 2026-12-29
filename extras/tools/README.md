# Tools

- `esp.py`: builds, flashes and tests any example on any board in `boards.json`
- `boards.json`: the boards `esp.py` knows
- `capture2png.py`: turns screen captures printed on Serial into PNG files
  (`python3 capture2png.py --help`)

Run the commands below from the `ESP32PhoneDisplay` folder.

## Full regression: two steps

**`test all` is not the whole regression.** It never uses Bluetooth. Run both:

    extras/tools/esp.py test all      # step 1: hands-free
    extras/tools/esp.py test ble      # step 2: you connect an iPhone or iPad

Both must end in PASS.

With an iPhone or iPad plugged into the Mac, one command does both:

    extras/tools/esp.py test all --device

It installs a debug build of the app on the device, **replacing the installed RemoteGFX** (reinstall
from the App Store or Xcode afterwards), starts it and connects. The device must be unlocked,
trusted, in Developer Mode, with Bluetooth allowed for the app. `test ble --device` runs only the
Bluetooth test. Use `--device NAME` if several are connected. Connecting by itself needs
RemoteGFX branch `debug-autoconnect` until it is merged.

## What you can run without the app source

The iOS app's source (`RemoteGFX`) is private. Without it you can use `run`, `build`, `test host`,
and `test ble` without `--device`, connecting by hand from the released app. `test wifi`,
`test all` and `--device` build the app: without its source, the WiFi and device steps cannot run.

## Setup

**Folders.** Keep the repositories side by side. The web examples and tests need
`ESP32WebDisplay`; the WiFi test needs the app, `RemoteGFX` (private).

    some-folder/
      ESP32PhoneDisplay/
      ESP32WebDisplay/
      RemoteGFX/

**Software.** PlatformIO. For the host tests: `make`, a C++ compiler, `git` and Python 3, plus
Node.js for the web tests. For the WiFi test: a Mac with Xcode and an iPhone simulator. If
`xcrun simctl` fails, run `sudo xcode-select -s /Applications/Xcode.app`.

**WiFi details.** Create `~/.esp_wifi_credentials`, outside every repository:

    WIFI_SSID="name"
    WIFI_PASSWORD="password"
    SOFTAP_PASSWORD="password for the board's own access point"

`esp.py` puts these into the examples when it builds them and prints `***` in place of the
passwords. The build cache, `~/.cache/esp-run`, does hold them.

## Running examples

    extras/tools/esp.py run                        # pick from a menu
    extras/tools/esp.py run WiFi_HelloWorld        # by name, or part of a name
    extras/tools/esp.py run BLE_SelfTest --seconds 30
    extras/tools/esp.py build BLE_HelloWorld       # compile only
    extras/tools/esp.py build --all --board s3     # compile everything; no board needed
    extras/tools/esp.py list
    extras/tools/esp.py boards

The list and the menu show sketches sitting directly in `examples/` first, then each folder under
it with its name as a heading, then `extras/tests`. Name a sketch without its folder.

`run` shows the Serial output until Ctrl-C, `--seconds` or `--until <text>`. The board is
detected from its chip; use `--board` and `--port` to choose.

## What each test does

**`test all`** (step 1; needs a board and a Mac) runs, in order:

1. `test host`
2. a compile of every example, Bluetooth ones included (they are **not** run)
3. `test wifi`

**`test host`** (no board): library and web code on the computer: fonts, readback, captures,
web page.

**`test wifi`** (board, Mac, iOS Simulator): runs `BLE_SelfTest` over WiFi. 7 drawing pages are
compared pixel by pixel with the app.

**`test ble`** (step 2; board and a real iPhone or iPad): the same 7 pages over Bluetooth.
The Simulator has no Bluetooth. Open RemoteGFX, tap Bluetooth and connect to `SelfTest` when asked.

`BLE_SelfTest` is the only sketch that any test runs. All others are only compiled.

The app connects by itself in `test wifi` only when its source has the debug option
`-autoConnectWiFi` (RemoteGFX branch `debug-autoconnect` until it is merged). Otherwise tap
Wi-Fi, then SelfTest, in the Simulator.

**Results.** Each run writes logs and `summary.json` to `../test-results/<date-time>/`.
Exit code 0: all passed. 1: something failed. 2: something could not run (`NOT RUN`).

**Not covered.** A passing run says nothing about:

- touch and buttons
- several displays at once
- disconnect and reconnect
- output on a real TFT
- the web display running on a board (only its host tests)
- any board you did not run it on
- Bluetooth or WiFi sketches other than `BLE_SelfTest`, beyond compiling

Try touch and reconnecting by hand after changes to the protocol or a transport.

## Adding a board

Add an entry to `boards.json`:

- `about`: one line, shown by `esp.py boards`
- `chip`: the name esptool reports, for example `ESP32-C3`
- `options`: lines for `platformio.ini`
- `flags` (optional): compiler flags, for example `-DBOARD_HAS_PSRAM`

Automatic detection picks the first board with a matching chip.

## If something goes wrong

- `no board found on USB`: A charge-only cable. Or an unusual USB serial chip: name it with `--port`
- `more than one board`: Use `--port`
- `could not read the chip type`: Wrong port, or another program has the Serial port open
- `needs WiFi details`: `~/.esp_wifi_credentials` is missing or incomplete
- `no self test result`: The app never connected

The `pio_env` files in the examples belong to an older runner; `esp.py` ignores them.
