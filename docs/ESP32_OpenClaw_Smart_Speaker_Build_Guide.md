# Build an ESP32 Smart Speaker for OpenClaw

A smart speaker doesn't have to send its audio directly to a commercial voice assistant. With an ESP32-S3, an I2S microphone, a small speaker amplifier, and an OpenClaw server on your network, you can build a push-to-talk voice interface for your own agent.

In this project, the ESP32 records a question when you hold a button. It sends the recording over Wi-Fi to a small service on your OpenClaw computer. That service transcribes the audio locally with Whisper, passes the text to OpenClaw, and uses Piper to turn the response into speech. The ESP32 then plays the response through its speaker.

The article walks through the hardware one component at a time. Each test sketch is independent, making it easier to find a wiring or configuration problem before combining everything.

> **Project status:** The individual microphone, speaker, and button tests were used successfully during this build. The complete Wi-Fi bridge and firmware should be treated as a prototype that still needs end-to-end testing on your hardware.

## How the system works

~~~mermaid
flowchart LR
    A["ESP32 microphone"] -->|"Audio over Wi-Fi"| B["Local voice bridge"]
    B -->|"Speech to text"| C["OpenClaw"]
    C -->|"Response text"| B
    B -->|"Piper speech audio"| D["ESP32 speaker"]
~~~

In this guide, **openclaw-server** refers to the computer running the bridge and OpenClaw. Replace it with your server's resolvable LAN hostname or IP address if necessary. Your Mac and ESP32 must both be able to resolve the name; a name that works on the Mac through mDNS does not necessarily resolve on the ESP32. If it does not resolve, use the server's LAN IP address in the firmware.

The longer project files are in the [openclaw-smart-speaker GitHub repository](https://github.com/atlantageek/openclaw-smart-speaker). Refer to the repository for the combined hardware sketch, voice bridge, and OpenClaw firmware.

Whisper and Piper run locally. Whether the **transcribed text** stays local depends on the language model configured in OpenClaw: if OpenClaw uses a cloud model, the text is sent to that provider.

## Parts list

| Component | Purpose |
|---|---|
| ESP32-S3 development board | Captures audio, connects to Wi-Fi, and controls the speaker |
| INMP441 I2S microphone module | Captures your voice |
| MAX98357A I2S amplifier module | Converts I2S audio to amplified speaker output |
| Passive 4–8 Ω speaker | Plays OpenClaw's response |
| Momentary push button | Starts and stops recording |
| Optional illuminated button | Provides a flashing indicator while waiting |
| 1 kΩ resistor | Limits current to the optional button LED |
| Breadboard and jumper wires | Prototype the circuit |
| USB data cable | Powers and programs the ESP32 |
| Computer running OpenClaw | Runs the gateway and local voice bridge |

The prototype used an **ESP32-S3 N16R8**, which has 16 MB of flash and 8 MB of PSRAM.

For a more polished enclosure, a small full-range driver such as the Dayton Audio DMA58-4 can be connected to the amplifier's speaker terminals.

## Important electrical notes

- Power the **INMP441 from 3.3 V**.
- Connect the passive speaker **only between the MAX98357A speaker + and − outputs**. Do not connect either speaker terminal to ESP32 GND.
- All signal grounds—the ESP32, microphone, and amplifier—must be connected together.
- Use a **data-capable** USB cable. Some USB cables only provide power.
- On the prototype, the amplifier worked from the ESP32's **3V3** pin. This provides less maximum output power than a suitable 5 V supply, but avoids assuming that the board's 5VIN pin supplies 5 V while powered over USB.
- The optional button LED requires current limiting. The example uses a **1 kΩ series resistor**.

## 1. Set up the Arduino IDE

Install the Arduino IDE and the **ESP32 by Espressif Systems** board package.

1. Open **Settings** or **Preferences**.
2. Add Espressif's board manager URL if the ESP32 package is not already available.
3. Open **Boards Manager** and search for **ESP32**.
4. Install **ESP32 by Espressif Systems**.
5. Select **Tools → Board → ESP32 Arduino → ESP32S3 Dev Module**.

For the N16R8 board used here, the working configuration was:

| Setting | Value |
|---|---|
| Board | ESP32S3 Dev Module |
| Flash mode | QIO, where selectable |
| Flash size | 16 MB, where selectable |
| PSRAM | OPI PSRAM |
| USB CDC On Boot | Enabled for native USB serial |
| USB Mode | Hardware CDC and JTAG |
| Serial Monitor speed | 115200 baud |

Board-menu options vary between ESP32 package versions and board profiles. Use the setting that matches your actual module; an N16R8 marking alone does not establish the layout of every vendor's development board.

For the ESP32-S3 native USB connection, **USB CDC On Boot** allows the sketch's Serial output to appear through USB. If you use a separate USB-to-UART interface instead, the appropriate serial setting can differ. See [Espressif's USB CDC guide](https://docs.espressif.com/projects/arduino-esp32/en/latest/tutorials/cdc_dfu_flash.html).

### Find the port on a Mac

Connect the ESP32 and run:

~~~bash
ls /dev/cu.*
~~~

A native USB connection may appear as:

~~~text
/dev/cu.usbmodem21201
~~~

The number can change after a reset. Select the current device under **Tools → Port**.

During upload, seeing this message is normal:

~~~text
Hard resetting via RTS pin...
~~~

To confirm a successful upload, look for the earlier **Hash of data verified** messages as well. A reset message alone does not prove the sketch has started correctly.

### If upload fails

Close Serial Monitor and try entering download mode manually:

1. Hold **BOOT**.
2. Press and release **RST/EN**.
3. Release **BOOT**.
4. Select the newly appearing serial port.
5. Upload again.
6. If necessary, press **RST/EN** after upload to start the sketch.

## 2. Test the ESP32 and its RGB LED

Before connecting the microphone or amplifier, upload this sketch. The example board has an addressable RGB LED on **GPIO 48**. Other ESP32-S3 boards may use a different pin or may not have one.

~~~cpp
#define RGB_PIN 48

void setup() {
  Serial.begin(115200);
  delay(2000);

  Serial.println("ESP32-S3 started");
}

void loop() {
  Serial.println("LED ON");
  rgbLedWrite(RGB_PIN, 0, 30, 0);  // Green
  delay(1000);

  Serial.println("LED OFF");
  rgbLedWrite(RGB_PIN, 0, 0, 0);   // Off
  delay(1000);
}
~~~

Open Serial Monitor at **115200 baud**. You should see:

~~~text
ESP32-S3 started
LED ON
LED OFF
~~~

The RGB LED should alternate between green and off every second. If the LED blinks but serial output is missing, check the selected port and USB serial configuration. If the port disappears briefly after reset, wait for it to return and select it again.

## 3. Wire and test the speaker

The MAX98357A accepts digital audio over I2S. The ESP32 supplies a clock, a word-select signal, and audio data.

### Speaker wiring

Disconnect USB power while wiring.

| ESP32-S3 | MAX98357A |
|---|---|
| 3V3 | VIN |
| GND | GND |
| GPIO 16 | BCLK or BCK |
| GPIO 17 | LRC, LRCLK, or WS |
| GPIO 18 | DIN |

Connect speaker positive to **SPK+** and speaker negative to **SPK−**.

On the module used in this project, SD and GAIN were left unconnected during the successful speaker test. Breakout boards can differ, so check the module's documentation if yours stays silent.

### Verify amplifier power

With USB power connected, set your multimeter to **DC volts**. Measure directly across MAX98357A GND (black probe) and VIN (red probe). You should measure approximately **3.3 V** for this wiring.

### Speaker test sketch

Open and upload the speaker test sketch:

[speaker-test/speaker-test.ino](https://github.com/atlantageek/openclaw-smart-speaker/blob/main/speaker-test/speaker-test.ino)

You should hear a steady tone. Disconnect power or upload another sketch to stop it.

The MAX98357A expects Philips I2S timing, which is why the sketch uses the Philips slot configuration. See the [Arduino ESP32 I2S documentation](https://docs.espressif.com/projects/arduino-esp32/en/latest/api/i2s.html).

## 4. Wire and test the microphone

The INMP441 is an I2S microphone. In the final project, it shares the clock and word-select lines with the speaker amplifier.

| ESP32-S3 | INMP441 |
|---|---|
| 3V3 | VDD |
| GND | GND |
| GPIO 16 | SCK |
| GPIO 17 | WS |
| GPIO 15 | SD |
| GND | L/R |

Tying L/R to GND selects the microphone's left I2S channel.

The microphone SD pin is its **audio data output**. It is not the same signal as the amplifier's SD shutdown/mode pin.

### Microphone test sketch

Open and upload the microphone test sketch:

[mic-test/mic-test.ino](https://github.com/atlantageek/openclaw-smart-speaker/blob/main/mic-test/mic-test.ino)

Open Serial Monitor at **115200**. The values should change when you talk, clap, or make another sound near the microphone.

If they remain at zero:

1. Check that VDD has approximately 3.3 V relative to GND.
2. Verify SCK → GPIO 16.
3. Verify WS → GPIO 17.
4. Verify SD → GPIO 15.
5. Verify L/R → GND.

## 5. Wire and test the push-to-talk button

Use a normally open momentary switch. Connect one switch contact to **GPIO 4** and the other to **GND**.

The sketch enables the ESP32's internal pull-up resistor. The pin reads HIGH when the button is released and LOW when pressed.

If the illuminated button has four terminals, two may be for the switch and two for its LED. With the button disconnected from power, use your meter's continuity or resistance mode to identify the pair that closes only while pressed.

### Button test sketch

Open and upload the button test sketch:

[button-test/button-test.ino](https://github.com/atlantageek/openclaw-smart-speaker/blob/main/button-test/button-test.ino)

Each press and release should produce one message. If the monitor continuously reports presses and releases, disconnect the button and verify the correct switch contacts. The internal pull-up should keep GPIO 4 high when the switch is open.

### Optional illuminated button

If you have identified the LED's polarity and are using a suitable low-current LED, connect:

~~~text
GPIO 5 ── 1 kΩ resistor ── LED+
GND ───────────────────── LED−
~~~

Keep the LED wiring separate from the switch contacts. The complete firmware uses GPIO 5 to flash the button LED while waiting for OpenClaw. If the illuminated switch has a built-in circuit or a specified operating voltage, check its rating before connecting it.

## 6. Test the combined hardware

Once the individual tests work, use the combined hardware sketch:

[voice-hardware-test/voice-hardware-test.ino](https://github.com/atlantageek/openclaw-smart-speaker/blob/main/voice-hardware-test/voice-hardware-test.ino)

The combined sketch plays startup tones, uses the button on GPIO 4, reads the microphone while the button is held, and prints microphone levels to Serial Monitor.

The microphone and speaker share the I2S clock and word-select signals. Their data lines remain separate: microphone data uses GPIO 15, while speaker data uses GPIO 18. Full-duplex I2S channels share clock signals when configured together. See [Espressif's I2S guide](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/peripherals/i2s.html).

This sketch verifies the hardware. It does not yet send audio to OpenClaw.

## 7. Verify OpenClaw on the server

Log in to the computer that runs OpenClaw:

~~~bash
ssh YOUR_USERNAME@openclaw-server
~~~

Replace the username and IP address with your own if needed. Check the gateway:

~~~bash
openclaw gateway status
~~~

Then test an agent turn:

~~~bash
openclaw agent \
  --agent main \
  --session-id esp32-voice \
  --message "Reply with exactly: voice bridge ready."
~~~

A successful response should include **voice bridge ready.** This verifies that OpenClaw can receive a text message from the machine that will run the bridge.

## 8. Install local speech recognition and speech synthesis

The project uses **Faster Whisper** for speech-to-text, **Piper** for text-to-speech, and Piper voice **en_GB-alba-medium**.

On the OpenClaw computer:

~~~bash
mkdir -p ~/openclaw-voice
cd ~/openclaw-voice
~~~

Create and activate a Python environment:

~~~bash
python3 -m venv .venv
source .venv/bin/activate
~~~

If Ubuntu reports that venv is missing:

~~~bash
sudo apt install python3-venv
~~~

Then retry creating the environment. Install the packages:

~~~bash
python -m pip install --upgrade pip
python -m pip install flask faster-whisper piper-tts "av==18.1.1"
~~~

The repository also includes [openclaw-voice-server/requirements.txt](https://github.com/atlantageek/openclaw-smart-speaker/blob/main/openclaw-voice-server/requirements.txt) for its server dependencies. Consult that file for the versions used by the repository.

The PyAV version is pinned because Faster Whisper 1.2.1 can fail with PyAV 19 when reading audio files. PyAV 19 removed an argument that older Faster Whisper releases use. See the [PyAV changelog](https://pyav.basswood.io/docs/stable/development/changelog.html).

Download the Whisper model:

~~~bash
python -c 'from faster_whisper import WhisperModel; WhisperModel("base.en", device="cpu", compute_type="int8"); print("Whisper model ready")'
~~~

Download Alba:

~~~bash
python -m piper.download_voices en_GB-alba-medium
~~~

These commands need internet access to download the models. Once downloaded, the speech processing itself runs locally.

### Test Piper

~~~bash
python -m piper \
  -m en_GB-alba-medium \
  -f test.wav -- \
  "The voice bridge is ready."
~~~

### Test Whisper

~~~bash
python -c 'from faster_whisper import WhisperModel; m = WhisperModel("base.en", device="cpu", compute_type="int8"); segments, info = m.transcribe("test.wav", language="en"); print("Transcript:", " ".join(s.text.strip() for s in segments))'
~~~

You should see approximately:

~~~text
Transcript: The voice bridge is ready.
~~~

This checks that Piper can generate speech and Whisper can read it back.

## 9. Install the voice bridge

The bridge receives raw audio from the ESP32, transcribes it, asks OpenClaw for a response, and sends speech audio back.

[openclaw-voice-server/voice_bridge.py](https://github.com/atlantageek/openclaw-smart-speaker/blob/main/openclaw-voice-server/voice_bridge.py)

Copy it to the OpenClaw computer. If you downloaded it to your Mac's Downloads folder, run this command in a **Mac Terminal**, outside the SSH session:

~~~bash
scp ~/Downloads/voice_bridge.py \
  YOUR_USERNAME@openclaw-server:~/openclaw-voice/
~~~

On the OpenClaw computer:

~~~bash
cd ~/openclaw-voice
source .venv/bin/activate
~~~

Before starting the bridge, check its listen address in voice_bridge.py. The original prototype binds to a specific IP; change the host in the final app.run call to the server's actual LAN IP, or use host='0.0.0.0' to listen on all IPv4 interfaces. Binding to all interfaces exposes the bridge to every network attached to the server, so use a firewall to restrict access to your trusted LAN. The hostname openclaw-server is used by clients; it does not change the server's bind address automatically.

Create a shared key and start the bridge:

~~~bash
export VOICE_BRIDGE_KEY='replace-with-a-long-private-key'
python voice_bridge.py
~~~

Leave the terminal open while testing. After the models load, the bridge is reachable at **openclaw-server:8080** if that name resolves on your network.

> The prototype uses HTTP on the local network. The shared key and audio are **not encrypted in transit**. Use it only on a trusted network and do not forward port 8080 to the internet.

The bridge invokes the OpenClaw agent, so keep OpenClaw's normal tool permissions and approval protections in place. Anyone who can use the button or obtain access to the bridge may be able to issue requests to the agent.

## 10. Upload the OpenClaw firmware

[openclaw-voice-fw/openclaw-voice-fw.ino](https://github.com/atlantageek/openclaw-smart-speaker/blob/main/openclaw-voice-fw/openclaw-voice-fw.ino)

Open the sketch in Arduino IDE. Near the top, update:

~~~cpp
const char* WIFI_SSID = "YOUR_WIFI_NAME";
const char* WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";
const char* BRIDGE_KEY = "CHANGE_ME";
const char* BRIDGE_URL = "http://openclaw-server:8080/talk";
~~~

Use the **same bridge key** that you set on the OpenClaw computer. Change the hostname to an address the ESP32 can resolve if needed.

The ESP32-S3 needs a compatible **2.4 GHz Wi-Fi network**.

Upload the sketch and open Serial Monitor at **115200**. The ESP32 should connect to Wi-Fi and print its IP address.

### Arduino folder tip

Arduino compiles every .ino file in the same sketch folder. Keep only one copy of this sketch in its folder. A file such as openclaw-voice-fw_old.ino in the same folder can cause “redefinition” errors.

## 11. Have a conversation

1. Confirm that the Python bridge is running.
2. Confirm that the ESP32 connected to Wi-Fi.
3. Hold the push-to-talk button.
4. Ask a short question.
5. Release the button.
6. The onboard RGB LED—and optional button LED—flash while the bridge is processing.
7. The speaker plays the response.

The prototype records up to **10 seconds** per button press.

Watch the bridge terminal for messages like:

~~~text
Heard: What time is it?
Reply: ...
~~~

The ESP32 Serial Monitor reports when it is sending audio and playing the reply.

Local transcription, the OpenClaw agent, and speech synthesis all take time. On the OptiPlex, expect a noticeable pause, especially for the first request after starting the bridge.

## Troubleshooting

| Symptom | What to check |
|---|---|
| ESP32 port disappears | Wait for USB to reconnect; reselect the port. If needed, use BOOT + RST to enter download mode. |
| Upload succeeds but sketch does not run | Check the board profile, flash mode, and whether the device is still in download mode. |
| Nothing prints | Check the port, 115200 baud, and USB CDC setting. Press RST after opening the monitor. |
| Speaker is silent | Measure amplifier VIN-to-GND, check BCLK/LRC/DIN wiring, and verify the speaker is on SPK+ and SPK−. |
| Microphone peak stays at zero | Check 3.3 V power, GPIO 15/16/17, and L/R → GND. |
| Button always appears pressed | Check that the switch—not the LED—is connected between GPIO 4 and GND. |
| Bridge returns 401 | The bridge key in the sketch does not match VOICE_BRIDGE_KEY. |
| Bridge returns 422 | No speech was recognized; speak closer or check the microphone level. |
| Bridge returns 502 | OpenClaw failed or returned an unexpected response. Check the bridge terminal and OpenClaw status. |
| ESP32 cannot reach bridge | Check that both devices are on the same LAN, the bridge is running, the IP is correct, and the firewall permits TCP port 8080. |
| A tone repeats while waiting | The speaker audio buffer may be underrunning; use the current firmware and check the bridge/serial logs. |
| Arduino reports redefinition | Remove or move duplicate .ino files from the sketch folder. |

## Where to go next

Once the basic conversation works, possible improvements include a dedicated enclosure, a startup service for the bridge, a wake word, better handling of long responses, and a more secure authenticated transport.

The custom carrier PCB for this project is still **preliminary**. Its copper routing passed KiCad's checks, but microphone orientation, module fit, and antenna clearance should be physically verified before ordering it.
