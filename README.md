# OpenClaw Smart Speaker

A push-to-talk voice interface for [OpenClaw](https://github.com/openclaw/openclaw), built with an ESP32-S3, an I2S microphone, and a small speaker amplifier.

Hold a button to speak, release it to send your request, and listen to the response through the speaker. A local bridge uses Faster Whisper for speech recognition and Piper for speech synthesis.

> **Project status:** This is a prototype. The individual microphone, speaker, and button tests have been used successfully; the complete Wi-Fi voice path should be tested end to end on your own hardware.

## How it works

~~~mermaid
flowchart LR
    ESP["ESP32-S3 microphone"] -->|"Wi-Fi audio"| Bridge["Local voice bridge"]
    Bridge -->|"Whisper transcript"| Agent["OpenClaw"]
    Agent -->|"Response text"| Bridge
    Bridge -->|"Piper audio"| Speaker["ESP32-S3 speaker"]
~~~

1. The ESP32 records audio while the push-to-talk button is held.
2. It sends the recording to the voice bridge on your local network.
3. Faster Whisper transcribes the recording locally.
4. The bridge sends the text to an OpenClaw agent.
5. Piper generates the spoken response locally, and the ESP32 plays it.

The ESP32's onboard RGB LED and an optional illuminated button can flash while the bridge is processing. The current firmware allows up to **10 seconds** of recording per press.

## Hardware

- ESP32-S3 development board. The prototype uses an N16R8 board with 16 MB flash and 8 MB PSRAM.
- INMP441 I2S microphone.
- MAX98357A I2S amplifier module.
- Passive 4–8 Ω speaker.
- Normally open momentary push button.
- Optional button LED and a 1 kΩ current-limiting resistor.
- Breadboard, jumper wires, and a USB data cable.
- A computer running OpenClaw and the voice bridge on the same LAN.

### Wiring

Power off the ESP32 while making connections.

| ESP32-S3 | INMP441 | MAX98357A | Other |
|---|---|---|---|
| 3V3 | VDD | VIN | |
| GND | GND and L/R | GND | Button switch contact |
| GPIO 16 | SCK | BCLK | Shared I2S clock |
| GPIO 17 | WS | LRC / WS | Shared I2S word select |
| GPIO 15 | SD | | Microphone data |
| GPIO 18 | | DIN | Speaker data |
| GPIO 4 | | | Other button switch contact |
| GPIO 5 | | | Optional button LED positive, through 1 kΩ |
| GPIO 48 | | | Onboard RGB LED on the prototype board |

Connect the optional button LED negative lead to GND. Confirm its polarity and electrical rating before connecting it; the two switch contacts and the two LED contacts are separate.

Connect the speaker **only between the amplifier's SPK+ and SPK− terminals**. Do not connect either speaker lead to ground. Power the INMP441 from **3.3 V**. The prototype also powers the MAX98357A from 3.3 V, which limits maximum output compared with a suitable 5 V supply.

The microphone's **SD** pin is a data output. It is unrelated to the amplifier's **SD** shutdown/mode pin. The prototype left the amplifier SD and GAIN pins unconnected; breakout-board defaults can vary.

## Repository contents

| Path | Purpose |
|---|---|
| [button-test/button-test.ino](button-test/button-test.ino) | Test the push-to-talk button |
| [mic-test/mic-test.ino](mic-test/mic-test.ino) | Test the microphone |
| [speaker-test/speaker-test.ino](speaker-test/speaker-test.ino) | Test the amplifier and speaker |
| [voice-hardware-test/voice-hardware-test.ino](voice-hardware-test/voice-hardware-test.ino) | Test the combined voice hardware |
| [openclaw-voice-server/voice_bridge.py](openclaw-voice-server/voice_bridge.py) | Local speech and OpenClaw bridge |
| [openclaw-voice-server/requirements.txt](openclaw-voice-server/requirements.txt) | Python server dependencies |
| [openclaw-voice-fw/openclaw-voice-fw.ino](openclaw-voice-fw/openclaw-voice-fw.ino) | ESP32 voice firmware |
| [docs/](docs/) | Project documentation |

## Setup

### 1. Prepare OpenClaw

Install and configure OpenClaw on your server. Confirm the gateway is running:

~~~bash
openclaw gateway status
~~~

Test a request using the main agent:

~~~bash
openclaw agent --agent main --session-id esp32-voice \
  --message "Reply with exactly: voice bridge ready."
~~~

The response should include `voice bridge ready.` If your agent has another ID, adjust the bridge configuration accordingly.

### 2. Test the ESP32 hardware

Install the **ESP32 by Espressif Systems** Arduino board package. For the prototype N16R8 board, select **ESP32S3 Dev Module**, 16 MB flash, OPI PSRAM, and the USB settings appropriate to the connected port. With native USB, **USB CDC On Boot → Enabled** was used for serial output.

Upload the test sketches individually in this order:

1. [Speaker test](speaker-test/speaker-test.ino)
2. [Microphone test](mic-test/mic-test.ino)
3. [Button test](button-test/button-test.ino)
4. [Combined hardware test](voice-hardware-test/voice-hardware-test.ino)

Open Serial Monitor at **115200 baud**. Confirm you hear the speaker, microphone values change when you speak, and button presses are detected.

Arduino compiles every `.ino` file in a sketch's folder. Keep old copies outside the active sketch folder to avoid duplicate-definition errors.

### 3. Set up the voice bridge

Clone this repository onto the computer that runs OpenClaw:

~~~bash
git clone https://github.com/atlantageek/openclaw-smart-speaker.git
cd openclaw-smart-speaker/openclaw-voice-server
~~~

Create an isolated Python environment and install the repository's server dependencies:

~~~bash
python3 -m venv .venv
source .venv/bin/activate
python -m pip install --upgrade pip
python -m pip install -r requirements.txt
~~~

For the prototype setup, download the local speech models:

~~~bash
python -c 'from faster_whisper import WhisperModel; WhisperModel("base.en", device="cpu", compute_type="int8"); print("Whisper ready")'
python -m piper.download_voices en_GB-alba-medium
~~~

The bridge uses the **en_GB-alba-medium** voice. Model downloads require internet access; transcription and speech synthesis run locally after installation.

> **Dependency note:** Faster Whisper 1.2.1 and PyAV 19 can produce an error about `metadata_errors`. If you encounter it, check the requirements and install a compatible version, such as `python -m pip install 'av==18.1.1'`.

Check the listen address in `voice_bridge.py`. Set it to the server's LAN IP, or to `0.0.0.0` if you deliberately want it to listen on all IPv4 interfaces. Restrict LAN access with your firewall.

Set a private shared key and start the bridge:

~~~bash
export VOICE_BRIDGE_KEY='replace-with-a-long-private-key'
python voice_bridge.py
~~~

Leave the terminal open during testing. Use the same key in the ESP32 firmware.

### 4. Configure and upload the voice firmware

Open [openclaw-voice-fw/openclaw-voice-fw.ino](openclaw-voice-fw/openclaw-voice-fw.ino) in Arduino IDE. Set your Wi-Fi credentials, shared bridge key, and bridge URL in the sketch. The prototype uses a URL in this form:

~~~text
http://openclaw-server:8080/talk
~~~

Replace `openclaw-server` with a hostname that the ESP32 can resolve, or use the server's LAN IP. A hostname that works on a Mac through mDNS may not resolve on the ESP32. Use a compatible **2.4 GHz** Wi-Fi network.

Upload the sketch, open Serial Monitor at **115200**, and check that the ESP32 connects to Wi-Fi. Hold the button while speaking, then release it. Watch the bridge terminal for the transcript and OpenClaw response.

## Security and privacy

This prototype sends audio and the shared key over **unencrypted HTTP**. Use it only on a trusted network, restrict access to the bridge, and do not expose its port to the internet. Keep the key out of public commits.

Whisper and Piper run locally, but the transcript may still leave your network if OpenClaw is configured to use a cloud model. OpenClaw's usual agent permissions and approval rules still apply; anyone able to use the speaker or access the bridge may be able to issue requests.

## Troubleshooting

| Problem | Check |
|---|---|
| ESP32 serial port disappears | Wait for USB to reconnect and reselect the port; try BOOT + RST for download mode if necessary. |
| No serial output | Confirm the correct port, USB CDC setting, and 115200 baud. Press RST after opening Serial Monitor. |
| Speaker is silent | Check VIN-to-GND voltage, I2S wiring, and the speaker terminals. |
| Microphone values do not change | Check 3.3 V, GPIO 15/16/17, and L/R connected to GND. |
| Button is always pressed | Verify the switch contacts and their GPIO 4/GND wiring. |
| Bridge returns 401 | Match the key in the firmware and `VOICE_BRIDGE_KEY`. |
| ESP32 cannot reach the bridge | Check Wi-Fi, hostname resolution, bridge bind address, firewall, and port 8080. |
| Duplicate definition errors | Remove extra `.ino` files from the active sketch folder. |

## Carrier PCB

A carrier-board design has been explored for the plug-in modules. Treat it as **preliminary**: verify microphone orientation, all module clearances, power wiring, and ESP32 antenna clearance before manufacturing.
