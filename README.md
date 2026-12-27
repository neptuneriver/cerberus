# cerberus

A bronze gatekeeper with three eyes for the Waveshare ESP32-S3-LCD-1.47. It shows what a door
and its Yale lock are doing, and carries the lock's Bluetooth to Home Assistant.

| Part | Means |
| --- | --- |
| The great eye | The lock. Welded shut is locked, open is unlocked |
| The left eye | Opens while the door itself stands open |
| The right eye | Opens when the camera sees a person outside |
| Rings of light | Someone pressed the doorbell |
| The bolt | Slides home as the lock turns |
| Red-hot metal | Needs you: left open after dark, jammed, or the bolt thrown while the door is open |
| A green statue with blank eyes | It has lost touch, so it claims nothing |

Two rules are built in:

- **It never shows "locked" on a guess.** No answer means the green statue. Even if Home Assistant's
  computer dies without warning, it notices within about half a minute. It only knows what Home Assistant
  knows, though, so do the check at the end of step 4.
- **The button can lock the door. Nothing in here can unlock it.**

You don't need an SD card. Every pixel is worked out by the board itself.

## 1. See it now (nothing to install)

1. Take out the SD card and peel off the film with the green tab.
2. Plug the board into your computer.
3. In Chrome, open https://web.esphome.io and choose **Connect**. Pick **USB JTAG/serial debug unit**.
4. Choose **Install**, then the file `firmware/cerberus-demo.bin`. This replaces whatever is on the board now.

The screen shows a growing line of ember for a few seconds, then tells its story: every face, one after the
other. It says DEMO at the top, because it isn't looking at a real door.

- **Next scene:** press the small button on the left (screen facing you, plug at the bottom).
- **Bronze looks blue?** Hold that button for 5 seconds. It swaps red and blue and remembers it.
- **Board doesn't show up in Chrome?** Hold that button while you plug the board in, then try again.
- **Screen stays dark afterwards?** Unplug the board and plug it back in.

## 2. Put it on your network

```bash
brew install esphome          # once
bash setup.sh                 # asks for your Wi-Fi, makes a key, writes secrets.yaml
esphome run cerberus.yaml     # with the board plugged in, choose the USB port
```

The first build takes a while, because it downloads the compiler. After that, updates go over Wi-Fi
with the same command. There is nothing to edit. Now move the board to its place by the door: it goes on
telling its story until step 4.

## 3. The lock

1. **Yale Access app.** Set the lock up, give it a name you will recognise, like *Front Door*, and calibrate
   it. If you mount the DoorSense magnet too, the lock also knows whether the door is open.
2. **Apple Home.** Pair the lock with it directly. The 8-digit HomeKit code is on the side of the lock,
   under the battery cover. This keeps working when the board or Home Assistant is down. Do it before
   step 4: some Yale locks only report changes by themselves while they are paired with Apple Home.

Don't also share the lock through HomeKit Bridge, or it appears twice.

## 4. Home Assistant

1. **Add the board.** It shows up under Settings > Devices & services. Paste the key from `setup.sh`.
2. **Let it lock the door.** Open the board's entry under ESPHome, choose Configure and turn on
   *Allow the device to perform Home Assistant actions*. Without this the button does nothing.
3. **Fetch the lock's key.** Add the *August* integration and sign in with your Yale Access account, which has
   to be an owner of the lock. (If your app is called Yale Home, add *Yale Home* instead.) It only fetches the
   key. It shows no lock of its own, because yours has no bridge.
   Sign in once and wait: several tries in a row get refused for a while.
4. **Add the lock.** Home Assistant offers it as *Yale Access Bluetooth*. Confirm it. If it asks for a key,
   reload the August integration once.
5. **Tell cerberus what to watch.** Open its page in Home Assistant and fill in the boxes. You find the names
   under Settings > Devices & services > Entities.
6. **Check it before you trust it.** Turn the bolt by hand, both ways, and watch the eye follow. If it
   doesn't, turn on *always connected* in the Yale Access Bluetooth options. It uses more of the lock's
   battery.

| Box | What to put in | Looks like |
| --- | --- | --- |
| Watch lock | The lock from *Yale Access Bluetooth* | `lock.front_door` |
| Watch door | Its door sensor (DoorSense), or another door contact | `binary_sensor.front_door_door` |
| Watch person | The camera's *Person detected* | `binary_sensor.front_door_person_detected` |
| Watch doorbell | The camera's or reader's *Doorbell* | `event.front_door_doorbell` |
| Watch battery | The lock's battery | `sensor.front_door_battery` |

Only the lock is needed. About 8 seconds after you fill in the last box, cerberus starts afresh and looks at
the real door. A box that is empty or wrong does no harm: that eye stays shut. Without a door sensor it says
"the bolt is home" rather than "the gate is shut", because it can't know.

**UniFi Access:** its door entity says "closed" even when no door contact is wired to the hub. Use it for
*Watch door* only if there is one.

## What Home Assistant gets

| Entity | Use |
| --- | --- |
| State | What it sees, in words |
| Needs attention | On while the metal is red. Good for a phone alert |
| Say | Type something and it is struck into the bronze for a minute |
| Watch ... | What it watches. Change them any time |
| Brightness, Brightness at night | How bright the screen is. Red always goes to full |
| Little light | The light on the back, on or off |

`esphome.cerberus_say` does the same as *Say* from an automation or a Siri shortcut:

```yaml
action: esphome.cerberus_say
data:
  words: "Dinner is ready"
  seconds: 120
```

## The button

- **Short press:** tells you whether it's locked and how full the lock's battery is.
- **Hold for a second:** locks the door. The eye closes as you hold. If the lock doesn't follow within
  12 seconds, it says so.

## If something is off

| What you see | Try |
| --- | --- |
| Bronze looks blue | While it tells its story, hold the left button for 5 seconds. Emptying *Watch lock* brings the story back |
| Specks or torn lines | In `common/board.yaml`, set `data_rate: 40MHz` |
| Upside down | `screen_rotation: "180"` in `cerberus.yaml` |
| It starts over every 15 minutes | ESPHome does that until Home Assistant is connected |
| Updates over Wi-Fi can't find the board | Quit any VPN app first, or plug the board into the Mac again |
| Green statue, "the house is silent" | Home Assistant isn't connected to the board |
| Green statue, "I cannot see the gate" | Home Assistant is, but the lock isn't answering. Check *Watch lock*, or move the board closer |
| The same, after it had worked | The Yale app may have changed the lock's key. Reload the August integration once |
| The eye doesn't follow a bolt turned by hand | The check at the end of step 4 |
| The lock drops out often | Give the lock its own cheap ESP32 as a Bluetooth proxy, and remove `bluetooth_proxy` and `esp32_ble_tracker` from `common/home.yaml` |

Keep the board indoors where nobody can read it through a window.

## For whoever works on it next

| Where | What |
| --- | --- |
| `components/cerberus/face.*` | Draws. Plain C++, knows nothing about ESPHome |
| `components/cerberus/mood.*` | Decides. Same |
| `components/cerberus/story.h` | The story it tells until it knows a lock |
| `components/cerberus/cerberus.*`, `__init__.py` | Ties them to ESPHome. Draws on core 0, so the lock's Bluetooth on core 1 never waits |
| `common/board.yaml` | Pins and parts of the board |
| `common/home.yaml` | Wi-Fi, Home Assistant, Bluetooth, the boxes |
| `tests/test.cpp` | `make test`. The first test guards the "never on a guess" rule |

Tested so far: the checks in `make test`, and the real firmware in a chip emulator, with a stand-in for
Home Assistant talking to it. Not tested yet: the screen, Wi-Fi and Bluetooth of the real board, and the lock.

`firmware/cerberus-demo.bin` was built from `demo.yaml`: no Wi-Fi, no Bluetooth, no settings.
The lettering is Cinzel, under the SIL Open Font License (`third-party/Cinzel-OFL.txt`).
