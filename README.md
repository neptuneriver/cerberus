# Cerberus

I built Cerberus so I could glance at one little screen and answer two questions. Did I close the door? Did I lock it?

It’s easy to mix those up. I can turn the deadbolt while the door is wide open. The lock will tell me the bolt moved, and it’ll be right. To know whether the door actually closed, I need a second reading from a door sensor.

So I gave my little bronze gatekeeper three eyes. The big one watches my Yale lock, the one on the left watches the door, and the one on the right watches for someone outside.

![Four screens drawn by Cerberus. The door is closed and locked, the door is open, the lock is jammed, and the lock has stopped answering.](docs/cerberus-states.png)

*From left to right, I’m seeing a closed and locked door, an open door, a jammed lock, and a lock that isn’t answering. I used sample readings to draw these screens.*

I’m using a **Waveshare ESP32-S3-LCD-1.47**. It’s a tiny computer with a screen and a button. It draws the whole bronze face itself, so I don’t need an SD card. It also relays Bluetooth between my lock and Home Assistant, the software I use to run my smart home.

## How I read the face

| What I see | What it tells me |
| --- | --- |
| The big eye looks welded shut | The lock reports that the bolt is out. I need a door sensor to confirm the door is shut too. |
| The big eye is open | I check the bolt and the message. The door may be unlocked or open. |
| The little eye on the left opens | The door sensor says the door is open. |
| The little eye on the right opens | The camera saw someone, or someone rang the bell. The eye stays open for a little while afterward. |
| Rings of light spread across the bronze | Someone pressed the doorbell. |
| The bolt slides across the screen | I can follow the lock as it turns. |
| The bronze turns red | The lock jammed, the bolt is out with the door open, or I’ve left the door open or unlocked too long. |
| The face turns green and the eyes go blank | I’ve lost a reading. I check the message to see which connection needs attention. |

### What if the last reading said “locked”?

If Home Assistant disconnects, Cerberus stops using that reading. But what if the computer running Home Assistant loses power and never gets a chance to say goodbye?

Every 10 seconds, Cerberus asks Home Assistant for the time. After about 35 seconds with no word back, the face turns green. A reply tells me Home Assistant is still there. It can’t tell me if the lock missed a turn of the bolt. That’s why I do the [hand test in Step 4](#how-i-check-the-lock).

**The button can ask Home Assistant to lock the door.** There’s no unlock command in this project. I keep the board indoors, somewhere people outside can’t read it through a window.

## 1. Try the demo

I’d start here if I just wanted to see the face. All I need is the board, a USB cable that carries data, and Chrome. I can skip to [Step 2](#2-connect-the-board-to-wi-fi) if I’m ready to use my own lock.

**Installing the demo replaces the program currently on the board.** The demo file has no Wi-Fi, Bluetooth, or Home Assistant settings.

1. I take out the SD card if there’s one in the slot and peel off the screen film with the green tab.
2. I plug the board into my computer.
3. In Chrome, I open [ESPHome Web](https://web.esphome.io), choose **Connect**, and pick **USB JTAG/serial debug unit**.
4. I choose **Install** and select `firmware/cerberus-demo.bin` from the folder I unzipped.

A little line of glowing metal grows across the screen while the board gets ready. After a few seconds, the face starts cycling through the scenes. **DEMO** at the top means I’m watching sample readings. Nothing on that screen tells me what’s happening at my door yet.

With the screen facing me and the USB plug at the bottom, I use the small button on the left.

| If I want to… | Here’s what I do |
| --- | --- |
| Skip to the next scene | I tap the button. |
| Fix bronze that looks blue | I hold the button for 5 seconds in demo mode. It swaps red and blue and remembers the change. |
| Get Chrome to see the board | I hold the button while plugging the board in, then try **Connect** again. |
| Wake up a dark screen after the install | I unplug the board and plug it back in. |

## 2. Connect the board to Wi-Fi

For my real door, I use **ESPHome** to build the program with my own settings and install it on the board. The files ending in `.yaml` are where I keep those settings. On my Mac, I open Terminal in the unzipped `cerberus` folder. I leave the board plugged in and run these lines one at a time.

```bash
brew install esphome          # once
bash setup.sh                 # asks for your Wi-Fi, makes a key, writes secrets.yaml
esphome run cerberus.yaml     # with the board plugged in, choose the USB port
```

I use my **2.4 GHz Wi-Fi**. The password won’t appear while I type. The setup script creates `secrets.yaml` on my Mac and copies a new key to my clipboard if it can. I save the key in KeePassXC for Step 4. If I miss it, I can find it next to `api_key` in that file. I keep the file private.

The first build takes a while because ESPHome downloads the tools it needs. I pick the board’s USB port for that first install. For later updates, I can run the last command again over Wi-Fi. I only need the setup script again if I mean to replace my settings and key.

I can now move the board near the lock. It’ll keep showing **DEMO** until I tell it which lock to watch. I can do that in Home Assistant without editing any files.

## 3. Set up the Yale lock

1. **Yale Access.** I give the lock a name I’ll recognize, like *Front Door*, and follow the app’s calibration steps. That teaches the lock where the bolt stops. If I install the DoorSense magnet too, the lock can report whether the door itself is open.
2. **Apple Home.** I pair the lock directly using the 8-digit HomeKit code on its side, under the battery cover. I do this before Step 4 because some Yale locks only report changes on their own once they’re paired with Apple Home. Direct pairing also lets me keep using Apple Home if the board or Home Assistant goes down.

I leave this lock out of **HomeKit Bridge**. Otherwise I end up with two copies in Apple Home.

## 4. Connect everything in Home Assistant

I use two different keys in this step. The key from Step 2 lets Home Assistant talk to **the board**. My Yale account supplies a separate Bluetooth key so Home Assistant can talk to **the lock**.

1. **Add the board.** I open **Settings > Devices & services**, look for Cerberus under ESPHome, and paste the key I saved from `setup.sh`.
2. **Give the button permission to work.** I open the board’s ESPHome entry, choose **Configure**, and turn on **Allow the device to perform Home Assistant actions**. Without that permission, holding the button won’t lock the door.
3. **Get the Bluetooth key.** I add the *August* integration and sign in with my Yale Access account. I need to be an owner of the lock. If my app is called *Yale Home*, I use the *Yale Home* integration instead. I sign in once and wait because repeated attempts can temporarily block me. With my setup there’s no bridge, so I don’t expect a lock to appear under August. I’m using it to get the key.
4. **Add the lock.** I confirm the *Yale Access Bluetooth* device that Home Assistant finds. If it asks me for a key, I reload the August integration once.
5. **Choose what Cerberus watches.** I open **Settings > Devices & services > Entities**. An *entity ID* is the name Home Assistant uses for one thing it tracks. I copy each ID into the matching box on the Cerberus device page. The examples below show the format.

| Box on the Cerberus page | What I look for | Example entity ID |
| --- | --- | --- |
| Watch lock | My lock under *Yale Access Bluetooth* | `lock.front_door` |
| Watch door | DoorSense or another door contact sensor | `binary_sensor.front_door_door` |
| Watch person | The camera’s *Person detected* sensor | `binary_sensor.front_door_person_detected` |
| Watch doorbell | The camera’s or entry reader’s *Doorbell* event | `event.front_door_doorbell` |
| Watch battery | The lock’s battery level | `sensor.front_door_battery` |

**Only Watch lock is required.** About 8 seconds after my last change, the board restarts with the new names. If I leave Watch lock blank, I get the demo. If I enter a lock ID that doesn’t answer, I get the green face.

A missing or incorrect optional ID leaves that reading out. For example, without a door sensor, the little door eye stays shut. Cerberus can say “The bolt is home” but can’t tell me “The gate is shut.”

**If I use UniFi Access, I check the wiring first.** The hub can report “closed” even when it has no door sensor wired to it. I only use that reading for Watch door if there’s a real sensor connected.

### How I check the lock

1. With the door shut, I lock it **by hand**. The big eye should close. When I unlock it, the eye should open again.
2. If I’ve set up a door sensor, I leave the bolt pulled back and open the door. The little eye on the left should open. When I close the door, that eye should close too. The big one should stay awake because I haven’t locked up yet.

Testing by hand matters because it tells me whether the lock reports a change that Home Assistant didn’t ask for. If the big eye misses a turn, I enable **always connected** in the Yale Access Bluetooth options and try again. That uses more of the lock’s battery.

## How I use the button at the door

Once **DEMO** disappears, the button has a different job.

- **A quick tap** shows the lock reading for about 5 seconds. If I’ve set up Watch battery and have a reading, I see the percentage too.
- **Holding for about 1.2 seconds** sends one request to lock an unlocked door. The big eye starts to close while I hold the button. I wait for the lock to report back. If it still hasn’t confirmed after 12 seconds, I’ll see “The bolt did not move” unless a more urgent warning is showing.

## When the face turns red

| What happened | When I get a warning |
| --- | --- |
| The lock reports a jam | As soon as Cerberus gets the reading |
| The bolt is out while the door is open | After 4 seconds, if I have a door sensor |
| The door is open or unlocked after dark | After 5 minutes by default |
| The door is open or unlocked during the day | No time limit by default |

Home Assistant tells Cerberus when the sun goes down. If I leave the door unlocked all afternoon, I still get the full 5 minutes after sunset. I can change the two time limits with `night_grace` and `day_grace` in `cerberus.yaml`. A value of `0s` turns off that time limit.

## What I can do in Home Assistant

| What I see | How I use it |
| --- | --- |
| State | I can read what Cerberus sees in plain words. |
| Needs attention | This turns on when the face turns red. I can use it to trigger a phone alert. |
| Say | I type a short message, up to 48 characters. It stays on the screen for a minute. Alarms take priority. |
| Watch … | I can change the entity IDs whenever I need to. |
| Brightness and Brightness at night | I set the screen brightness for day and night. A red warning or a doorbell ring brings it up to full brightness. |
| Little light | I can switch the light on the back of the board on or off. |

I can also send a message from an automation or a Siri shortcut with `esphome.cerberus_say`. For example, this puts “Dinner is ready” on the screen for 120 seconds, or two minutes.

```yaml
action: esphome.cerberus_say
data:
  words: "Dinner is ready"
  seconds: 120
```

## If something looks wrong

| What I see | What I check first |
| --- | --- |
| The bronze looks blue | I clear **Watch lock** to get back to the demo, hold the left button for 5 seconds, then put the lock ID back. |
| Specks or torn lines on the screen | I set `data_rate: 40MHz` in `common/board.yaml` and install the updated program. |
| The picture is upside down | I set `screen_rotation: "180"` in `cerberus.yaml` and install the updated program. |
| The board restarts every 15 minutes | I check whether Home Assistant has connected yet. ESPHome restarts while it’s waiting for that connection. |
| ESPHome can’t find the board for a Wi-Fi update | I quit my VPN app or plug the board back into the Mac. |
| Green face with “The house is silent” | I check the connection between Home Assistant and the board. |
| Green face with “I cannot see the gate” | Home Assistant is connected, but the lock isn’t answering. I check **Watch lock** and move the board closer to the lock. |
| “I cannot see the gate” after it had been working | The Yale app may have changed the lock’s Bluetooth key. I reload the August integration once. |
| Turning the bolt by hand doesn’t change the big eye | I repeat [the hand test](#how-i-check-the-lock) with **always connected** turned on. |
| The lock keeps dropping out | I can give the lock its own inexpensive ESP32 to relay Bluetooth. If I do that, I remove `bluetooth_proxy` and `esp32_ble_tracker` from `common/home.yaml` on this board. |

## How I find my way around the code

I find it easiest to follow a single doorbell press. Home Assistant tells the board the bell rang. The board passes that news to the part I call **Mood**. Mood decides to open the right eye and start the rings. **Face** draws them. The lock reading stays exactly where it was.

| File | What I keep there |
| --- | --- |
| `cerberus.yaml` and `demo.yaml` | The starting settings for the live board and the offline demo |
| `common/board.yaml` | The screen, button, backlight, little light, and the pins they use |
| `common/home.yaml` | Wi-Fi, Bluetooth, the Home Assistant controls, and the lock request |
| `components/cerberus/cerberus.*` and `__init__.py` | The connection to ESPHome. I draw on core 0 so the work on core 1 can keep up with Home Assistant and the lock’s Bluetooth. |
| `components/cerberus/mood.*` | How I turn the readings into a message, a warning, and instructions for moving the eyes |
| `components/cerberus/face.*` | How I draw the metal, eyes, bolt, and letters, one row of pixels at a time |
| `components/cerberus/animation_math.h` | The small calculations that Face and Mood share |
| `components/cerberus/story.h` | The sample readings in the demo, in the order they play |
| `tests/test.cpp` | The checks I run on my computer with `make test` |
| `tools/bake_glyphs.py` and `components/cerberus/glyphs.h` | The tool that turns the font into small tables of pixels, and the tables the board uses |

### What I’ve tested

I can run `make test` from the project folder without the board. Face and Mood are plain C++, so the tests can feed them sample readings and check the pictures and messages. The first test looks for a locked picture or message when the readings don’t support it. It also measures how long the previous picture hangs around as the face changes.

The original firmware also ran in a chip emulator, a program that imitates the board, with a stand-in for Home Assistant. **I still need to test the screen, Wi-Fi, Bluetooth, and Yale lock together on the actual hardware.**

I’ve included the original `firmware/cerberus-demo.bin` built from `demo.yaml`. The lettering is Cinzel, licensed under the [SIL Open Font License](third-party/Cinzel-OFL.txt).
