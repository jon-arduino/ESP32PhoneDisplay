# Tools

| File | What it does |
|---|---|
| `esp.py` | Builds, flashes and tests any example on any board in `boards.json` |
| `boards.json` | The boards `esp.py` knows |
| `capture2png.py` | Turns screen captures printed on Serial into PNG files (`python3 capture2png.py --help`) |

Run the commands below from the `ESP32PhoneDisplay` folder.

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

`run` shows the Serial output until Ctrl-C, `--seconds` or `--until <text>`. The board is
detected from its chip; use `--board` and `--port` to choose.

## Regression tests

    extras/tools/esp.py test all

| Test | What it checks | Needs | Hands-free |
|---|---|---|---|
| `test host` | Library and web code on the computer: fonts, readback, captures, web page | No board | Yes |
| `test wifi` | `BLE_SelfTest` over WiFi: 7 drawing pages compared pixel by pixel with the app | Board, Mac, Simulator | Yes, see below |
| `test ble` | The same 7 pages over Bluetooth | Board, a real iPhone or iPad | No: you connect |
| `test all` | `host`, then every example compiles, then `wifi` | Board, Mac, Simulator | Yes, see below |

The app connects by itself only when its source has the debug option `-autoConnectWiFi`
(RemoteGFX branch `debug-autoconnect` until it is merged). Otherwise tap Wi-Fi, then SelfTest,
in the Simulator. The Simulator has no Bluetooth.

**Results.** Each run writes logs and `summary.json` to `../test-results/<date-time>/`.
Exit code 0: all passed. 1: something failed. 2: something could not run (`NOT RUN`).

**Not covered.** A passing run says nothing about:

- touch and buttons
- several displays at once
- disconnect and reconnect
- output on a real TFT
- the web display running on a board (only its host tests)
- any board you did not run it on

Try touch and reconnecting by hand after changes to the protocol or a transport.

## Adding a board

Add an entry to `boards.json`:

- `about`: one line, shown by `esp.py boards`
- `chip`: the name esptool reports, for example `ESP32-C3`
- `options`: lines for `platformio.ini`
- `flags` (optional): compiler flags, for example `-DBOARD_HAS_PSRAM`

Automatic detection picks the first board with a matching chip.

## If something goes wrong

| Symptom | Likely cause |
|---|---|
| `no board found on USB` | A charge-only cable. Or an unusual USB serial chip: name it with `--port` |
| `more than one board` | Use `--port` |
| `could not read the chip type` | Wrong port, or another program has the Serial port open |
| `needs WiFi details` | `~/.esp_wifi_credentials` is missing or incomplete |
| `no self test result` | The app never connected |

The `pio_env` files in the examples belong to an older runner; `esp.py` ignores them.
