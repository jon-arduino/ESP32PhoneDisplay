# CLAUDE.md — ESP32PhoneDisplay

Arduino library that turns a phone into the TFT display of an ESP32. A sketch makes Adafruit_GFX
style calls; the library sends each as a short binary command over BLE or WiFi, and the phone draws
it. Touch and key events come back the same way. **This repository is public.**

## Related repositories (normally checked out side by side)

| Repository | What it is |
|---|---|
| `ESP32PhoneDisplay` (this one) | Library, protocol, examples, tools |
| `ESP32WebDisplay` | A web page as the display; depends on this library |
| `RemoteGFX` (private) | The iPhone and iPad app; holds the roadmap (`docs/Roadmap.md`) |

## Layout

- `src/GraphicsProtocol.h`: commands to the display. `src/Protocol.h`: messages back and capability bits.
- `src/ESP32PhoneDisplay.*`: the drawing API. `src/transport/`: BLE, WiFi, `MultiTransport`.
- Several displays: `src/GfxClients.h` (one transport, several viewers) and `src/GfxInputOwner.h` (who
  has touch and keys). Use them; don't write the same logic in a transport.
- `examples/`: sketches, in folders by audience (`1_Start_here` to `4_Showcase`). `extras/`: tools, host tests and test sketches (`tests/`).
- `docs/protocol.md`: wire format. `docs/plans/`: designs. Some status lines there are old; trust code, issues and the roadmap.

## Build, run, test

    extras/tools/esp.py list | boards
    extras/tools/esp.py run <example> [--seconds 30]
    extras/tools/esp.py build --all --board s3
    extras/tools/esp.py test all       # host, builds, WiFi. Full regression = this AND test ble
    extras/tools/esp.py test host      # no hardware
    extras/tools/esp.py test wifi      # board on USB, Mac with Xcode, iOS Simulator
    extras/tools/esp.py test ble       # board on USB, someone connects a real phone

Always give `--seconds` or `--until` when you run it yourself, or `run` never returns.
Boards are in `extras/tools/boards.json`; add one there. WiFi details come from
`~/.esp_wifi_credentials`. The `pio_env` files in the examples belong to an older runner; `esp.py`
ignores them.

## Rules

- Don't merge, tag or release without being asked. Put changes on a branch and open a draft PR.
- Never commit, print or log a WiFi password. `secrets.h` stays git-ignored.
- A protocol change touches the library, the app and the web page. Say which were updated and tested.
- When porting a demo, use the original source and change the display declarations; don't rewrite it.
- Say what was tested on real hardware and what was only tested on the host.

## Traps

- `WiFiTransport` takes up to four phones; a fifth is refused, and its app keeps retrying.
- WiFi and BLE together need WiFi modem sleep on; turning it off aborts.
- A frame is at most 4096 bytes (`GFX_MAX_FRAME_BYTES`); bitmaps are sent in strips.
- ESP32 core 2.x headers already define `FAIL`.
- The iOS Simulator has no Bluetooth.

## Release

Set the version in `library.properties` and `CHANGELOG.md`, merge, then tag `vX.Y.Z` on the merge
commit; the Arduino Library Manager reads the version from the tag. Release the app first, then
this library, then ESP32WebDisplay.

## Tests on the Mac

The person may be typing on the same Mac. Run test browsers headless and don't bring the
Simulator or any other window to the front: nothing may take keyboard focus.
