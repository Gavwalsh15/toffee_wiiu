# Using Toffee from other programs

Two ways in besides the window: `toffee-cli` for scripts and launchers, and a DSU server that
shares the GamePad's input with any DSU client, such as an emulator.

## toffee-cli

`dist\toffee-cli.exe` is built beside `Toffee.exe`. It prints to the console and stops cleanly on
Ctrl+C (the GamePad is told the stream ended).

```
toffee-cli ports                       list serial ports, marking the likely bridge
toffee-cli sources                     list the displays and windows that can be streamed
toffee-cli stream [options]            stream until stopped
toffee-cli input  [options]            print the GamePad's input as it arrives
toffee-cli pair   [options]            make the bridge forget its GamePad, print the new pairing code
                                       and wait until a GamePad pairs
toffee-cli dsu    [options]            serve the GamePad's input over DSU, no streaming
toffee-cli profiles                    show the config file and the profiles in it
toffee-cli profiles save <name> [opts] write the options as a profile in the config file
toffee-cli autostart install|remove|status   start toffee-cli when you log in
```

`toffee-cli help` lists the commands, `toffee-cli <command> --help` a command's options, and
`toffee-cli version` the version. `ports` and `sources` take `--json`, which prints one JSON array.

`stream`, `input`, `dsu` and `pair` connect to the bridge and share these options (`pair` takes only
`--port`, `--json` and `--antenna`):

| Option | Meaning |
| --- | --- |
| `--port <name>` | The bridge's serial port. By default the port that looks like the ESP32-C5. |
| `--json` | Print events as JSON lines. |
| `--dsu`, `--dsu-port <port>` | Also serve input over DSU (below). Default port 26760. |
| `--brightness <1-5>` | Set the GamePad screen's brightness (5 is the brightest). Default 3. |
| `--antenna <which>` | The C5-Zero's antenna: `onboard`, or `external` for one on its IPEX connector. The bridge restarts once to switch and keeps the choice, so leaving the option out later does not undo it. |
| `--profile <name>`, `--config <file>` | Take options from a profile in the config file (below). |
| `--keep-going` | Wait for a bridge, display, window or playback device that is not there yet, and carry on after losing one. Without it a missing one ends the command. |
| `--background` | Close the console window, for starting at login. |

With `--json` these commands also read lines from stdin while they run. `brightness <1-5>` sets the
GamePad screen's brightness, `rumble off` keeps the GamePad still whatever a game asks for, until
`rumble on`. A line that is not understood comes back as a `command` event. The `status` event
carries both as `brightness` and `rumble`, the brightness also after HOME with Plus or Minus.

### Profiles and the config file

Options can live in a config file instead of the command line. `toffee-cli profiles` prints where it
goes (`%LOCALAPPDATA%\Toffee\Toffee\config.ini`) and the profiles in it; `--config <file>` reads a
different file. It is plain INI: each `[section]` is a profile, and each line is an option name from
this page without its dashes. Options that take no value are `true`, `false`, `on` or `off`.

```ini
brightness = 3

[cemu]
dsu = true
window = "Cemu"
no-audio = true

[tv]
display = 1
audio-gain = 3
```

```
toffee-cli stream --profile cemu
toffee-cli stream --profile tv --brightness 5
```

`[default]` is applied first, then the chosen profile on top of it. Anything typed on the command
line wins over both, and a `--display` or `--window` replaces either one set before it. A profile
can turn off what `[default]` turns on; the command line cannot turn an option off. A profile can hold options for several commands: each command uses the ones it
takes and skips the rest, but a misspelled option, a missing profile or a bad line stops with a
message that names the file and line. `--profile` and `--config` themselves are command-line only.

`toffee-cli profiles save tv --display 1 --audio-gain 3` writes those options as `[tv]`, replacing
that section if it exists and leaving the rest of the file as it was.

### Starting at login

```
toffee-cli autostart install --profile tv
toffee-cli autostart status
toffee-cli autostart remove
```

`install` adds `toffee-cli stream --profile tv --keep-going --background` to your user's Run key,
so it starts when you log in. It needs no administrator rights, and `--command dsu` starts `dsu`
instead of `stream`. The profile is checked when you install it. It is not a Windows service:
capturing a display needs your desktop, which a service has no access to.

### stream

| Option | Meaning |
| --- | --- |
| `--display <n or name>` | Stream a display, by the number `sources` shows or part of its name. Default 0. |
| `--window <title>` | Stream the first window whose title contains the text, waiting for it to appear. Other windows may cover it. Closing it ends the command, unless `--keep-going` is given. |
| `--audio-device <name or ID>` | Capture this playback device, by part of its name or its ID (see `sources`). By default the one Windows uses. |
| `--no-audio`, `--audio-gain <x>` | Turn PC audio off, or set its boost (0.5 to 4, default 2). |
| `--menu <items>` | What holding HOME on the GamePad shows, in order: any of `brightness`, `volume`, `rumble` and `mute`, separated by commas, or `off`. Default all four. |
| `--touch-mouse` | The GamePad's touch screen moves the mouse. |
| `--virtual-pad`, `--xbox-layout` | Show the GamePad to Windows as an Xbox 360 controller (needs ViGEmBus). |
| `--source-wait <seconds>` | How long to wait for `--window`. Default 30. |
| `--seconds <n>` | Stop after this long. |

For example, streaming an emulator's window while its motion and touch input comes from the GamePad:

```
toffee-cli stream --window "Cemu" --dsu
```

### Output and exit codes

With `--json`, every line is an object with an `event` (`connecting`, `ready`, `waiting`,
`streaming`, `status`, `input`, `powerButton`, `audio`, `antenna`, `command`, `dsu`, `pair`,
`pairing`, `paired`, `stopped`) and a `message`. `status` also carries `streaming`, `ready` and `dsuClients`; `input` carries `buttons`,
`axes`, `accel`, `gyro`, `touch`, `touchX` and `touchY`. While the GamePad is on, both also carry:

| Field | Meaning |
| --- | --- |
| `battery` | 1 (nearly empty) to 6 (full), or 0 if unknown. The GamePad gives no level while it charges. |
| `batteryRaw` | The report's own battery byte. Its scale is not documented. |
| `pluggedIn`, `charging` | The charger is connected; the battery is being charged. |
| `headphones` | Headphones are plugged in. |
| `volume` | The volume slider, 0 to 255. |

`powerButton` comes when the GamePad's power button goes down or up, with `pressed`. The press that
switches the GamePad on does not count. `pairing` comes whenever the bridge waits for a new
GamePad, with the symbols to enter as `code` (for example `"spade heart diamond club"`).

| Code | Meaning |
| --- | --- |
| 0 | Finished normally |
| 1 | Failed (the reason is on stderr) |
| 2 | Bad command line |
| 3 | The bridge was not found |
| 4 | The display, window or playback device was not found |

## Input over DSU

Toffee runs a DSU server (the protocol Cemuhook introduced) that any DSU client can read: Cemu and
other emulators, or your own program.

1. Turn on **Settings → Input sharing**, or start `toffee-cli` with `--dsu`.
2. In the client, add a DSU server at `127.0.0.1`, port `26760`. In Cemu this is **Options → Input
   settings → DSU client**.
3. Map the buttons as for any controller.

How the GamePad appears:

- One controller in slot 0, with motion. It shows as disconnected until the GamePad is paired.
- The server only listens on `127.0.0.1`, so clients must run on the same PC and nothing else on your network can read your input.
- Face buttons follow their position: right is Circle, bottom is Cross, top is Triangle, left is
  Square. ZL and ZR are L2 and R2; `+` is Options and `-` is Share.
- The touch screen is scaled to a DualShock 4 touch pad.
- Accelerometer values are in g and the gyro in degrees per second. The accelerometer follows a
  DualShock 4, as DSU clients expect: x to the right, y out of the screen and z towards the bottom
  edge, so a GamePad lying flat reads +1 g on y. (Elsewhere in Toffee, `toffee-cli input` and the
  Inputs page show the GamePad's own order, where flat reads -1 on z.) The gyro is pitch, yaw and
  roll as the GamePad reports them. If tilting it moves the view the wrong way in a client, please
  report which axes.
- The battery is the GamePad's own level: 6 is full, 5 high, 4 medium, and 3 or less low. Plugged
  in, it is charging or charged.
- Clients can rumble it while streaming, with the protocol's unofficial
  [rumble messages](https://github.com/v1993/cemuhook-protocol#unofficial-rumble-controller-motor).
  It has one motor, which is either on or off, so the strength becomes how often it is switched on.
  Rumble stops 5 seconds after the client last asked for it.
- Stick positions are sent without Toffee's local dead zone. The DSU client can apply its own dead
  zone and calibration to the raw stick range.

`toffee-cli dsu --simulate` serves a fake controller (circling left stick, face buttons pressed in
turn) for trying a client's setup without a GamePad. It prints the rumble it receives.
