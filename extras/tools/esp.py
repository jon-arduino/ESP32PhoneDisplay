#!/usr/bin/env python3
"""Build, flash and test any example on any board.

    extras/tools/esp.py list                     examples
    extras/tools/esp.py boards                   known boards (boards.json)
    extras/tools/esp.py build BLE_SelfTest       compile only (--all for every example)
    extras/tools/esp.py run WiFi_HelloWorld      compile, flash, show Serial (Ctrl-C ends)
    extras/tools/esp.py run                      the same, picking the example from a menu
    extras/tools/esp.py test all                 every hands-free test (no Bluetooth)
    extras/tools/esp.py test host|ble|wifi       one test

See README.md in this folder for setup and what the tests do not cover.

The board is detected from the chip on USB; --board and --port override.
Needs PlatformIO.  Nothing is written inside the repository: builds go to
~/.cache/esp-run and logs to ../test-results (--results to change).

WiFi details come from ~/.esp_wifi_credentials:

    WIFI_SSID="name"
    WIFI_PASSWORD="password"
    SOFTAP_PASSWORD="password for the board's own access point"

Passwords are replaced with *** in everything this script prints or saves.

Exit code: 0 passed, 1 a test failed, 2 could not run.
"""
import argparse, json, os, re, shutil, subprocess, sys, time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]            # ESP32PhoneDisplay
WORKSPACE = ROOT.parent                               # folder holding the repos
WEB = WORKSPACE / "ESP32WebDisplay"
CACHE = Path.home() / ".cache" / "esp-run"
CREDENTIALS = Path.home() / ".esp_wifi_credentials"
PIO_HOME = Path.home() / ".platformio"
BOARDS = json.loads((Path(__file__).with_name("boards.json")).read_text())
ESPRESSIF_VID = 0x303A                                # the chip's own USB port
# USB serial chips found on ESP boards: Espressif, CP210x, CH34x, FTDI
BOARD_VIDS = {ESPRESSIF_VID, 0x10C4, 0x1A86, 0x0403}
SUMMARY = r"\[SelfTest\] (\d+) passed, (\d+) failed, (\d+) errors"
BUNDLE_ID = "jpl.RemoteGFX"

LIB_DEPS = [
    "h2zero/NimBLE-Arduino @ ^2.3.9",
    "adafruit/Adafruit GFX Library @ ^1.11.9",
    "adafruit/Adafruit BusIO",
    "adafruit/Adafruit ST7735 and ST7789 Library @ 1.12.0",
    "ESP32Async/AsyncTCP @ ^3.3.8",
]

secrets_seen = set()


class CannotRun(Exception):
    pass


def redact(text):
    for s in secrets_seen:
        text = text.replace(s, "***")
    return text


def say(text=""):
    print(redact(text), flush=True)


def pio():
    local = PIO_HOME / "penv" / "bin" / "pio"
    found = str(local) if local.exists() else shutil.which("pio")
    if not found:
        raise CannotRun("PlatformIO not found (looked in ~/.platformio and PATH)")
    return found


def pio_python():
    p = PIO_HOME / "penv" / "bin" / "python"
    return str(p) if p.exists() else sys.executable


# ── examples ──────────────────────────────────────────────────────────────────
def sketches(folder):
    """{name: path} of the sketch folders directly inside folder."""
    return {d.name: d for d in sorted(folder.glob("*")) if d.is_dir() and list(d.glob("*.ino"))}


def example_groups():
    """[(header, {name: path})]: examples/ itself first (no header), then each folder
    under it, then extras/tests. Both repos share a group of the same name."""
    top, groups, tests = {}, {}, {}
    for repo in (ROOT, WEB):
        top.update(sketches(repo / "examples"))
        for folder in sorted((repo / "examples").glob("*")):
            if folder.name not in top and (found := sketches(folder)):
                groups.setdefault(folder.name, {}).update(found)
        tests.update(sketches(repo / "extras" / "tests"))
    listed = [("", top)] + sorted(groups.items()) + [("extras/tests", tests)]
    return [(header, found) for header, found in listed if found]


def examples():
    """{name: path} of every example, in the order they are listed."""
    return {name: d for _, found in example_groups() for name, d in found.items()}


def show_examples(line):
    """Print the groups, one line(number, name, path) per example."""
    number = 0
    for header, found in example_groups():
        if header:
            say(f"\n{header}")
        for name, d in found.items():
            number += 1
            say(line(number, name, d))


def find_example(name):
    ex = examples()
    if name in ex:
        return ex[name]
    close = [n for n in ex if name.lower() in n.lower()]
    if len(close) == 1:
        return ex[close[0]]
    raise CannotRun(f"no example '{name}'" + (f" (did you mean: {', '.join(close)})" if close else ""))


def choose_example():
    """Show a numbered list and return the name picked."""
    if not sys.stdin.isatty():
        raise CannotRun("which example? (see: esp.py list)")
    names = list(examples())
    show_examples(lambda number, name, d: f"{number:3}  {name}")
    while True:
        try:
            answer = input("\nNumber or name (Enter to quit): ").strip()
        except (EOFError, KeyboardInterrupt):
            answer = ""
        if not answer:
            raise CannotRun("nothing chosen")
        if answer.isdigit() and 1 <= int(answer) <= len(names):
            return names[int(answer) - 1]
        try:
            return find_example(answer).name
        except CannotRun as e:
            say(e)


# ── board and port ────────────────────────────────────────────────────────────
def usb_ports():
    try:
        from serial.tools import list_ports
    except ImportError:
        raise CannotRun("pyserial is missing; install PlatformIO, or: pip install pyserial")
    return [p for p in list_ports.comports() if p.vid is not None]


def pick_port(wanted):
    ports = usb_ports()
    if wanted:
        for p in ports:
            if p.device == wanted:
                return p
        raise CannotRun(f"no USB serial port {wanted}")
    # hubs and display adapters also show up as serial ports
    others = [p.device for p in ports if p.vid not in BOARD_VIDS]
    ports = [p for p in ports if p.vid in BOARD_VIDS]
    if len(ports) == 1:
        return ports[0]
    if not ports:
        raise CannotRun("no board found on USB (a data cable?)" +
                        (f"; other ports, use --port if one is it: {', '.join(others)}" if others else ""))
    raise CannotRun("more than one board; pick with --port: " + ", ".join(p.device for p in ports))


def detect_chip(port):
    tool = PIO_HOME / "packages" / "tool-esptoolpy" / "esptool.py"
    cmd = [pio_python(), str(tool)] if tool.exists() else [pio_python(), "-m", "esptool"]
    r = subprocess.run(cmd + ["--port", port, "chip_id"], capture_output=True, text=True, timeout=60)
    m = re.search(r"(?:Chip is|Chip type:|Detecting chip type\.*)\s*(ESP32(?:-(?:S2|S3|C2|C3|C5|C6|H2|P4))?)",
                  r.stdout)
    if not m:
        raise CannotRun("could not read the chip type; use --board\n" + (r.stdout + r.stderr)[-600:])
    return m.group(1)


def choose_board(args):
    """(board name, port info or None)"""
    port = None
    if args.command != "build" or not args.board:
        port = pick_port(args.port)
    if args.board:
        if args.board not in BOARDS:
            raise CannotRun(f"unknown board '{args.board}' (see: esp.py boards)")
        return args.board, port
    chip = detect_chip(port.device)
    for name, b in BOARDS.items():
        if b["chip"] == chip:
            say(f"board: {name} ({chip} on {port.device})")
            return name, port
    raise CannotRun(f"{chip} is not in boards.json; add it there")


# ── building ──────────────────────────────────────────────────────────────────
def credentials():
    values = {}
    if CREDENTIALS.exists():
        for line in CREDENTIALS.read_text().splitlines():
            m = re.match(r'\s*(\w+)\s*=\s*"?(.*?)"?\s*$', line)
            if m:
                values[m.group(1)] = m.group(2)
    for key in ("WIFI_PASSWORD", "SOFTAP_PASSWORD"):
        if values.get(key):
            secrets_seen.add(values[key])
    return values


def c_string(s):
    return s.replace("\\", "\\\\").replace('"', '\\"')


def prepare(example, board, port, flags=()):
    """Make a throw-away PlatformIO project for one example and one board."""
    project = CACHE / "projects" / f"{example.name}-{board}"
    src = project / "src"
    shutil.rmtree(src, ignore_errors=True)
    src.mkdir(parents=True)
    CACHE.chmod(0o700)                                  # sources and firmware hold the WiFi password

    cred = credentials()
    needs_wifi = False
    for f in example.iterdir():
        if f.suffix not in (".ino", ".h", ".hpp", ".c", ".cpp") or f.name == "secrets.h":
            continue
        text = f.read_text(errors="surrogateescape")
        if re.search(r'"YOUR_(SSID|PASSWORD)"', text):
            needs_wifi = True
        for placeholder, key in (('"YOUR_SSID"', "WIFI_SSID"), ('"YOUR_PASSWORD"', "WIFI_PASSWORD"),
                                 ('"YOUR_AP_PASSWORD"', "SOFTAP_PASSWORD")):
            if cred.get(key):
                text = text.replace(placeholder, f'"{c_string(cred[key])}"')
        (src / f.name).write_text(text, errors="surrogateescape")

    wants_header = (example / "secrets.h.example").exists() or "-DSELFTEST_WIFI" in flags
    if wants_header:
        own = example / "secrets.h"
        if cred.get("WIFI_SSID") and cred.get("WIFI_PASSWORD"):
            (src / "secrets.h").write_text(
                "#pragma once\n"
                f'#define WIFI_SSID     "{c_string(cred["WIFI_SSID"])}"\n'
                f'#define WIFI_PASSWORD "{c_string(cred["WIFI_PASSWORD"])}"\n')
        elif own.exists():
            shutil.copy(own, src / "secrets.h")
            secrets_seen.update(re.findall(r'PASSWORD\s+"([^"]+)"', own.read_text()))
        else:
            needs_wifi = True
    if needs_wifi and not (cred.get("WIFI_SSID") and cred.get("WIFI_PASSWORD")):
        raise CannotRun(f"{example.name} needs WiFi details: put them in {CREDENTIALS} (see esp.py --help)")

    deps = [f"symlink://{ROOT}"] + LIB_DEPS
    if WEB.exists() and WEB in example.parents:
        deps += [f"symlink://{WEB}", "ESP32Async/ESPAsyncWebServer"]

    flags = list(flags) + BOARDS[board].get("flags", [])
    if port is not None and port.vid == ESPRESSIF_VID:
        flags.append("-DARDUINO_USB_CDC_ON_BOOT=1")

    ini = ["[env:run]", "platform = espressif32", "framework = arduino",
           "lib_ldf_mode = deep+", "monitor_speed = 115200"]
    ini += [f"{k} = {v}" for k, v in BOARDS[board]["options"].items()]
    ini += ["lib_deps ="] + [f"    {d}" for d in deps]
    if flags:
        ini.append("build_flags = " + " ".join(flags))
    (project / "platformio.ini").write_text("\n".join(ini) + "\n")
    return project


def stream(cmd, log=None, cwd=None):
    p = subprocess.Popen(cmd, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                         text=True, errors="replace")
    lines = []
    for line in p.stdout:
        lines.append(redact(line))
        if log is None:
            print(lines[-1], end="", flush=True)
    p.wait()
    if log:
        log.write_text("".join(lines))
    return p.returncode, lines


def build(example, board, port, flags=(), upload=False, log=None):
    project = prepare(example, board, port, flags)
    cmd = [pio(), "run", "-d", str(project), "-e", "run"]
    if upload:
        cmd += ["-t", "upload", "--upload-port", port.device]
    say(f"{'flashing' if upload else 'building'} {example.name} for {board} ...")
    code, lines = stream(cmd, log)
    if code:
        if log:
            say("".join(lines[-30:]))
        raise CannotRun(f"{example.name} did not {'flash' if upload else 'build'}" + (f"; see {log}" if log else ""))


# ── serial ────────────────────────────────────────────────────────────────────
def monitor(device, seconds=None, until=None, log=None, after_reset=None):
    """Reset the board and show what it prints.  Returns the match of `until`, or None."""
    import serial

    def open_port():
        s = serial.Serial()
        s.port, s.baudrate, s.timeout = device, 115200, 0.3
        s.dtr, s.rts = False, False
        s.open()
        return s

    s = open_port()
    s.rts = True
    time.sleep(0.1)
    s.rts = False
    if after_reset:
        after_reset()
    end = time.time() + seconds if seconds else None
    out = open(log, "w") if log else None
    pending = b""
    try:
        while end is None or time.time() < end:
            try:
                if s is None:
                    s = open_port()
                pending += s.read(256)
            except (serial.SerialException, OSError):     # native USB drops out during a reset
                s = None
                time.sleep(0.3)
                continue
            while b"\n" in pending:
                raw, pending = pending.split(b"\n", 1)
                line = redact(raw.decode(errors="replace").rstrip("\r"))
                print(line, flush=True)
                if out:
                    out.write(line + "\n")
                    out.flush()
                if until:
                    m = re.search(until, line)
                    if m:
                        return m
    except KeyboardInterrupt:
        pass
    finally:
        if out:
            out.close()
        if s:
            s.close()
    return None


# ── tests ─────────────────────────────────────────────────────────────────────
def results_dir(args):
    d = Path(args.results) if args.results else WORKSPACE / "test-results"
    d = d / time.strftime("%Y%m%d-%H%M%S")
    d.mkdir(parents=True, exist_ok=True)
    return d


def test_host(args, out):
    steps = [("library host tests", ["make", "-C", str(ROOT / "extras" / "hosttest"), "test"], None)]
    results = {}
    if not (WEB / "run_tests.sh").exists():
        say(f"web tests skipped: no ESP32WebDisplay folder next to {ROOT.name}")
    elif not (shutil.which("node") and shutil.which("npm")):
        say("NOT RUN  web tests: Node.js is not installed (https://nodejs.org)")
        results["web tests"] = None
    else:
        if not (WEB / "test" / "node_modules").exists():
            steps.append(("web test packages", ["npm", "ci", "--silent"], WEB / "test"))
        if not (WEB / "test" / "ref" / "gfx_ref").exists():
            steps.append(("web reference build", ["bash", "test/ref/build.sh"], WEB))
        steps.append(("web tests", ["bash", "run_tests.sh"], WEB))
    for i, (name, cmd, cwd) in enumerate(steps):
        log = out / f"host-{i}.log"
        try:
            code, lines = stream(cmd, log, cwd)
        except FileNotFoundError as e:
            code, lines = 127, [str(e)]
        results[name] = code == 0
        say(f"{'PASS' if code == 0 else 'FAIL'}  {name}")
        if code:
            say("".join(lines[-20:]))
    return results


def self_test(args, out, wifi):
    board, port = choose_board(args)
    launch = None
    if wifi:
        launch = prepare_simulator(out)
    elif args.device is not None:
        launch = prepare_device(args.device, out)
    build(find_example("BLE_SelfTest"), board, port,
          flags=["-DSELFTEST_WIFI"] if wifi else [], upload=True, log=out / "flash.log")
    if not launch:
        say("\n>>> On the iPhone or iPad: open RemoteGFX, tap Bluetooth, connect to SelfTest <<<\n")
    log = out / "serial.log"
    m = monitor(port.device, seconds=args.seconds or 240, until=SUMMARY, log=log, after_reset=launch)
    if not m:
        raise CannotRun(f"no self test result (did the app connect?); see {log}")
    if "GFXCAP" in log.read_text():
        subprocess.run([sys.executable, str(ROOT / "extras/tools/capture2png.py"), str(log),
                        "-o", str(out / "png"), "--scale", "4"])
    passed, failed, errors = map(int, m.groups())
    name = f"self test over {'WiFi' if wifi else 'Bluetooth'} ({board})"
    say(f"{'PASS' if not failed and not errors else 'FAIL'}  {name}: "
        f"{passed} passed, {failed} failed, {errors} errors")
    return {name: not failed and not errors}


def build_every_example(args, out):
    board, port = choose_board(args)
    failed = []
    for ex in examples().values():
        try:
            build(ex, board, port, log=out / f"build-{ex.name}.log")
            say(f"PASS  {ex.name}")
        except CannotRun as e:
            say(f"FAIL  {ex.name}: {e}")
            failed.append(ex.name)
    return {f"all {len(examples())} examples build ({board})": not failed}


def app_connects_by_itself(option="-autoConnectWiFi"):
    return any(option in f.read_text(errors="replace")
               for f in (WORKSPACE / "RemoteGFX").rglob("*.swift"))


def test_all(args, out):
    """Every test that needs nobody at the keyboard.  A step that cannot run is None."""
    if not app_connects_by_itself():
        say("NOTE: the app source here cannot connect by itself (RemoteGFX branch debug-autoconnect can).\n"
            "      Be ready to tap Wi-Fi, then SelfTest, in the Simulator.")
    results = {}
    steps = [("host tests", lambda: test_host(args, out)),
             ("example builds", lambda: build_every_example(args, out)),
             ("self test over WiFi", lambda: self_test(args, out, True))]
    if args.device is not None:
        steps.append(("self test over Bluetooth", lambda: self_test(args, out, False)))
    for title, step in steps:
        say(f"\n=== {title} ===")
        try:
            results.update(step())
        except (CannotRun, OSError, subprocess.SubprocessError) as e:
            say(f"NOT RUN  {title}: {e}")
            results[title] = None
    say("\n=== summary ===")
    for name, ok in results.items():
        say(f"{'NOT RUN' if ok is None else 'PASS' if ok else 'FAIL':8} {name}")
    return results


def build_app(udid, sdk, out, extra=()):
    """Debug build of the app for one simulator or device; returns the .app."""
    project = WORKSPACE / "RemoteGFX" / "RemoteGFX.xcodeproj"
    derived = CACHE / "DerivedData"
    code, lines = stream(["xcodebuild", "-project", str(project), "-scheme", "RemoteGFX", "-configuration", "Debug",
                          "-destination", f"id={udid}", "-derivedDataPath", str(derived), *extra, "build"],
                         out / f"xcodebuild-{sdk}.log")
    if code:
        say("".join(lines[-30:]))
        raise CannotRun("the app did not build")
    app = derived / f"Build/Products/Debug-{sdk}/RemoteGFX.app"
    if not app.exists():
        raise CannotRun(f"the app built, but is not at {app}")
    return app


def find_device(wanted, out):
    """(udid, name) of a connected iPhone or iPad."""
    listing = out / "devices.json"
    r = subprocess.run(["xcrun", "devicectl", "list", "devices", "--json-output", str(listing)],
                       capture_output=True, text=True)
    if r.returncode or not listing.exists():
        raise CannotRun("xcrun devicectl does not work (needs Xcode 15 or later): " + r.stderr[-300:])
    found = []
    for d in json.loads(listing.read_text())["result"]["devices"]:
        hw, link = d.get("hardwareProperties", {}), d.get("connectionProperties", {})
        name = d.get("deviceProperties", {}).get("name", "?")
        if hw.get("platform") != "iOS" or not hw.get("udid") or link.get("pairingState") != "paired":
            continue
        if wanted and wanted.lower() not in name.lower():
            continue
        found.append((link.get("transportType") != "wired", name, hw["udid"]))
    if not found:
        raise CannotRun("no paired iPhone or iPad" + (f" named like '{wanted}'" if wanted else "") +
                        ": connect it by USB, unlock it, tap Trust, and turn on Developer Mode")
    wired = [f for f in found if not f[0]]
    pick = wired or found
    if len(pick) > 1:
        raise CannotRun("more than one device; use --device NAME: " + ", ".join(f[1] for f in pick))
    return pick[0][2], pick[0][1]


def prepare_device(wanted, out):
    """Build the app, install it on a real device, and return a function that starts it."""
    if not (WORKSPACE / "RemoteGFX" / "RemoteGFX.xcodeproj").exists() or not shutil.which("xcrun"):
        raise CannotRun("--device needs a Mac with Xcode and the RemoteGFX repo next to this one")
    if not app_connects_by_itself("-autoConnectBLE"):
        say("NOTE: this app source cannot connect by itself (RemoteGFX branch debug-autoconnect can).\n"
            "      Be ready to tap Bluetooth, then SelfTest.")
    udid, name = find_device(wanted, out)
    say(f"building and installing a debug build on {name} (it replaces the installed RemoteGFX) ...")
    app = build_app(udid, "iphoneos", out, ["-allowProvisioningUpdates"])
    r = subprocess.run(["xcrun", "devicectl", "device", "install", "app", "--device", udid, str(app)],
                       capture_output=True, text=True)
    if r.returncode:
        raise CannotRun(f"could not install on {name}: {r.stderr[-400:]}")

    def launch():
        r = subprocess.run(["xcrun", "devicectl", "device", "process", "launch", "--device", udid,
                            "--terminate-existing", "--", BUNDLE_ID, "-autoConnectBLE", "SelfTest"],
                           capture_output=True, text=True)
        if r.returncode:
            say(f"Could not start the app (is {name} unlocked?). Open it by hand and connect to SelfTest.\n"
                + r.stderr[-300:])
    return launch


def prepare_simulator(out):
    """Build the app, put it in a simulator, and return a function that starts it."""
    project = WORKSPACE / "RemoteGFX" / "RemoteGFX.xcodeproj"
    if not project.exists() or not shutil.which("xcrun"):
        raise CannotRun("the WiFi test needs a Mac with Xcode and the RemoteGFX repo next to this one")
    try:
        listing = json.loads(subprocess.check_output(["xcrun", "simctl", "list", "devices", "available", "-j"],
                                                     stderr=subprocess.DEVNULL))
    except (subprocess.CalledProcessError, ValueError):
        raise CannotRun("xcrun simctl does not work: the active developer directory is probably the "
                        "Command Line Tools. Run: sudo xcode-select -s /Applications/Xcode.app "
                        "(or set DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer)")
    phones = [d for runtime, ds in sorted(listing["devices"].items(), reverse=True) if "iOS" in runtime
              for d in ds if d["name"].startswith("iPhone")]
    if not phones:
        raise CannotRun("no iPhone simulator installed")
    phone = next((d for d in phones if d["state"] == "Booted"), phones[0])
    udid = phone["udid"]
    say(f"building the app for {phone['name']} simulator ...")
    app = build_app(udid, "iphonesimulator", out)
    subprocess.run(["xcrun", "simctl", "boot", udid], capture_output=True)   # fails if already booted
    subprocess.run(["xcrun", "simctl", "bootstatus", udid, "-b"], check=True, capture_output=True)
    subprocess.run(["open", "-a", "Simulator"])
    subprocess.run(["xcrun", "simctl", "install", udid, str(app)], check=True)

    def launch():
        subprocess.run(["xcrun", "simctl", "terminate", udid, BUNDLE_ID], capture_output=True)
        subprocess.run(["xcrun", "simctl", "launch", udid, BUNDLE_ID, "-autoConnectWiFi", "SelfTest"],
                       check=True)
        say(">>> The app connects by itself. An app without that option: tap Wi-Fi, then SelfTest <<<")
    return launch


# ── command line ──────────────────────────────────────────────────────────────
def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("command", choices=["list", "boards", "build", "run", "test"])
    ap.add_argument("name", nargs="?", help="example name, or all|host|ble|wifi for test")
    ap.add_argument("--board")
    ap.add_argument("--port")
    ap.add_argument("--all", action="store_true", help="build: every example")
    ap.add_argument("--seconds", type=int, help="stop reading Serial after this long")
    ap.add_argument("--until", help="stop reading Serial at a line matching this")
    ap.add_argument("--device", nargs="?", const="", metavar="NAME",
                    help="test ble|all: run the app on a connected iPhone or iPad")
    ap.add_argument("--results", help="folder for test logs")
    args = ap.parse_args()

    if args.command == "list":
        show_examples(lambda number, name, d:
                      f"  {name:30} {ROOT.name if ROOT in d.parents else WEB.name}")
        return 0
    if args.command == "boards":
        for name, b in BOARDS.items():
            say(f"{name:8} {b['about']}")
        return 0

    # pyserial comes with PlatformIO's own Python
    if args.command in ("build", "run", "test") and args.name != "host":
        try:
            import serial  # noqa: F401
        except ImportError:
            if pio_python() != sys.executable:
                os.execv(pio_python(), [pio_python()] + sys.argv)

    if args.command == "build":
        if not args.all and not args.name:
            args.name = choose_example()
        board, port = choose_board(args)
        chosen = examples().values() if args.all else [find_example(args.name)]
        CACHE.mkdir(parents=True, exist_ok=True)
        failed = []
        for ex in chosen:
            try:
                build(ex, board, port, log=CACHE / f"build-{ex.name}-{board}.log" if args.all else None)
                say(f"PASS  {ex.name}")
            except CannotRun as e:
                say(f"FAIL  {ex.name}: {e}")
                failed.append(ex.name)
        return 1 if failed else 0

    if args.command == "run":
        args.name = args.name or choose_example()
        example = find_example(args.name)
        board, port = choose_board(args)
        build(example, board, port, upload=True)
        m = monitor(port.device, seconds=args.seconds, until=args.until)
        return 1 if args.until and not m else 0

    if args.name not in ("all", "host", "ble", "wifi"):
        raise CannotRun("test what? all, host, ble or wifi")
    out = results_dir(args)
    say(f"logs: {out}")
    if args.name == "all":
        results = test_all(args, out)
        if args.device is None:
            say("\nBluetooth was NOT tested.  A full regression also needs: esp.py test ble")
    elif args.name == "host":
        results = test_host(args, out)
    else:
        results = self_test(args, out, args.name == "wifi")
    (out / "summary.json").write_text(json.dumps(results, indent=2) + "\n")
    if False in results.values():
        return 1
    return 2 if None in results.values() else 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except CannotRun as e:
        say(f"error: {e}")
        sys.exit(2)
