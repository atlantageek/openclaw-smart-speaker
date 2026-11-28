/*
  ESP32-S3 voice hardware foundation: INMP441 + MAX98357A + push-to-talk button.

  Wiring
  ------
  ESP32-S3  -> INMP441               ESP32-S3 -> MAX98357A
  3V3       -> VDD                   3V3      -> VIN (5 V is OK later if available)
  GND       -> GND                   GND      -> GND
  GPIO 16   -> SCK / BCLK            GPIO 16  -> BCLK / BCK
  GPIO 17   -> WS / LRC              GPIO 17  -> LRC / WS
  GPIO 15   -> SD                    GPIO 18  -> DIN
  GND       -> L/R

  Push-to-talk button: one switch contact -> GPIO 4; opposite contact -> GND.
  The speaker connects only to MAX98357A SPK+ and SPK-.

  Behavior
  --------
  - Startup: two short ready tones.
  - Hold button: prints microphone peak level every 250 ms.
  - Press: short feedback tone; release sends audio to the local voice bridge.
  - While waiting for the bridge, the onboard RGB LED flashes blue.
*/

#include <Arduino.h>
#include <driver/i2s_std.h>
#include <math.h>
#include <WiFi.h>
#include <HTTPClient.h>

const char* WIFI_SSID = "MY-NETWORKSSID";
const char* WIFI_PASSWORD = "MY-WIFI-PASSWORD";
const char* BRIDGE_KEY = "chooseme";
const char* BRIDGE_URL = "http://openclaw-server:8080/talk";
constexpr size_t MAX_RECORD_SAMPLES = 16000 * 10;
int16_t* recording = nullptr;

constexpr gpio_num_t I2S_BCLK = GPIO_NUM_16;
constexpr gpio_num_t I2S_WS   = GPIO_NUM_17;
constexpr gpio_num_t MIC_DIN  = GPIO_NUM_15;
constexpr gpio_num_t AMP_DOUT = GPIO_NUM_18;
constexpr int TALK_BUTTON = 4;
constexpr int RGB_PIN = 48;
constexpr int BUTTON_LED_PIN = 5;

constexpr uint32_t SAMPLE_RATE = 16000;
constexpr int FRAMES_PER_BLOCK = 128;

i2s_chan_handle_t speakerChannel = nullptr;
i2s_chan_handle_t microphoneChannel = nullptr;

// 32-bit stereo frames: MAX98357A accepts the I2S output; INMP441 supplies left.
int32_t speakerFrames[FRAMES_PER_BLOCK * 2];
int32_t microphoneFrames[FRAMES_PER_BLOCK * 2];

void writeSpeakerBlock() {
  size_t bytesWritten = 0;
  ESP_ERROR_CHECK(i2s_channel_write(speakerChannel, speakerFrames,
                                    sizeof(speakerFrames), &bytesWritten,
                                    portMAX_DELAY));
}

void writeSilence() {
  memset(speakerFrames, 0, sizeof(speakerFrames));
  writeSpeakerBlock();
}

void playTone(float frequencyHz, uint32_t durationMs) {
  const uint32_t totalFrames = (SAMPLE_RATE * durationMs) / 1000;
  const float phaseStep = 2.0f * PI * frequencyHz / SAMPLE_RATE;
  float phase = 0.0f;

  for (uint32_t start = 0; start < totalFrames; start += FRAMES_PER_BLOCK) {
    const int framesThisBlock = min<uint32_t>(FRAMES_PER_BLOCK, totalFrames - start);

    for (int i = 0; i < FRAMES_PER_BLOCK; ++i) {
      int32_t sample = 0;
      if (i < framesThisBlock) {
        // 16-bit audio placed in the most-significant 16 bits of a 32-bit slot.
        sample = static_cast<int32_t>(sinf(phase) * 7000.0f) * 65536;
        phase += phaseStep;
        if (phase >= 2.0f * PI) phase -= 2.0f * PI;
      }
      speakerFrames[i * 2] = sample;
      speakerFrames[i * 2 + 1] = sample;
    }
    writeSpeakerBlock();
  }

  // End cleanly at silence rather than leaving the last waveform value in DMA.
  writeSilence();
}

int32_t readMicPeak() {
  size_t bytesRead = 0;
  ESP_ERROR_CHECK(i2s_channel_read(microphoneChannel, microphoneFrames,
                                   sizeof(microphoneFrames), &bytesRead,
                                   portMAX_DELAY));

  const int frameCount = bytesRead / (sizeof(int32_t) * 2);
  int32_t peak = 0;

  for (int frame = 0; frame < frameCount; ++frame) {
    // INMP441 is 24-bit, left-aligned in its 32-bit I2S slot. L/R is tied to GND,
    // selecting the left channel.
    const int32_t value = microphoneFrames[frame * 2] >> 8;
    const int32_t magnitude = value < 0 ? -value : value;
    if (magnitude > peak) peak = magnitude;
  }
  return peak;
}

void printMicLevel(int32_t peak) {
  const int bars = map(constrain(peak, 0, 2000000), 0, 2000000, 0, 40);

  Serial.print("Mic peak: ");
  Serial.print(peak);
  Serial.print("  ");
  for (int i = 0; i < bars; ++i) Serial.print('#');
  Serial.println();
}

// HTTPClient::POST blocks until the bridge responds, so a separate task keeps
// the light blinking throughout transcription, the agent turn, and synthesis.
volatile bool stopWaitingLight = false;
volatile bool waitingLightStopped = true;

void blinkWhileWaiting(void*) {
  while (!stopWaitingLight) {
    rgbLedWrite(RGB_PIN, 0, 0, 30);
    digitalWrite(BUTTON_LED_PIN, HIGH);
    for (int i = 0; i < 40 && !stopWaitingLight; ++i) vTaskDelay(pdMS_TO_TICKS(10));
    rgbLedWrite(RGB_PIN, 0, 0, 0);
    digitalWrite(BUTTON_LED_PIN, LOW);
    for (int i = 0; i < 40 && !stopWaitingLight; ++i) vTaskDelay(pdMS_TO_TICKS(10));
  }
  rgbLedWrite(RGB_PIN, 0, 0, 0);
  digitalWrite(BUTTON_LED_PIN, LOW);
  waitingLightStopped = true;
  vTaskDelete(nullptr);
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  Serial.println("ESP32-S3 voice hardware test starting");

  pinMode(TALK_BUTTON, INPUT_PULLUP);
  pinMode(BUTTON_LED_PIN, OUTPUT);
  digitalWrite(BUTTON_LED_PIN, LOW);
  rgbLedWrite(RGB_PIN, 0, 0, 0);

  // Create full-duplex I2S channels on one controller so speaker and microphone
  // share BCLK and WS safely.
  i2s_chan_config_t channelConfig =
      I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
  channelConfig.dma_desc_num = 6;
  channelConfig.dma_frame_num = FRAMES_PER_BLOCK;
  ESP_ERROR_CHECK(i2s_new_channel(&channelConfig, &speakerChannel,
                                  &microphoneChannel));

  i2s_std_config_t speakerConfig = {
    .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SAMPLE_RATE),
    .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
        I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO),
    .gpio_cfg = {
      .mclk = I2S_GPIO_UNUSED,
      .bclk = I2S_BCLK,
      .ws = I2S_WS,
      .dout = AMP_DOUT,
      .din = I2S_GPIO_UNUSED,
      .invert_flags = {.mclk_inv = false, .bclk_inv = false, .ws_inv = false},
    },
  };

  i2s_std_config_t microphoneConfig = {
    .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SAMPLE_RATE),
    .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
        I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO),
    .gpio_cfg = {
      .mclk = I2S_GPIO_UNUSED,
      .bclk = I2S_BCLK,
      .ws = I2S_WS,
      .dout = I2S_GPIO_UNUSED,
      .din = MIC_DIN,
      .invert_flags = {.mclk_inv = false, .bclk_inv = false, .ws_inv = false},
    },
  };

  ESP_ERROR_CHECK(i2s_channel_init_std_mode(speakerChannel, &speakerConfig));
  ESP_ERROR_CHECK(i2s_channel_init_std_mode(microphoneChannel, &microphoneConfig));
  ESP_ERROR_CHECK(i2s_channel_enable(speakerChannel));
  ESP_ERROR_CHECK(i2s_channel_enable(microphoneChannel));

  Serial.println("Ready: hold the button and speak near the microphone.");
  recording = (int16_t*)ps_malloc(MAX_RECORD_SAMPLES * sizeof(int16_t));
  if (!recording) recording = (int16_t*)malloc(MAX_RECORD_SAMPLES * sizeof(int16_t));
  if (!recording) { Serial.println("ERROR: audio buffer allocation failed"); while (true) delay(1000); }
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("Connecting to Wi-Fi");
  for (int i = 0; i < 40 && WiFi.status() != WL_CONNECTED; ++i) {
    delay(500); Serial.print('.');
  }
  if (WiFi.status() == WL_CONNECTED) { Serial.println(); Serial.println(WiFi.localIP()); }
  else Serial.println("\nWi-Fi failed; check credentials and restart.");
  playTone(660.0f, 100);
  delay(70);
  playTone(880.0f, 100);
}

void sendRecording(size_t samples) {
  if (WiFi.status() != WL_CONNECTED) { Serial.println("Wi-Fi is disconnected"); return; }
  HTTPClient http;
  http.begin(BRIDGE_URL);
  http.setTimeout(60000);
  http.addHeader("Content-Type", "application/octet-stream");
  http.addHeader("X-Voice-Key", BRIDGE_KEY);
  Serial.println("Sending audio; waiting for OpenClaw...");
  // Flush the old feedback tone out of the transmit DMA ring before the
  // blocking request, so the amplifier does not repeat it while waiting.
  for (int i = 0; i < 8; ++i) writeSilence();
  TaskHandle_t blinkTask = nullptr;
  stopWaitingLight = false;
  waitingLightStopped = false;
  if (xTaskCreate(blinkWhileWaiting, "voice_wait_led", 2048, nullptr, 1,
                  &blinkTask) != pdPASS) {
    Serial.println("Could not start waiting light");
    waitingLightStopped = true;
  }
  int status = http.POST((uint8_t*)recording, samples * sizeof(int16_t));
  stopWaitingLight = true;
  while (!waitingLightStopped) vTaskDelay(pdMS_TO_TICKS(10));
  rgbLedWrite(RGB_PIN, 0, 0, 0);
  if (status != 200) {
    Serial.printf("Bridge error: %d\n", status);
    if (status > 0) Serial.println(http.getString());
    http.end(); return;
  }
  int remaining = http.getSize();
  if (remaining < 0 || remaining % 2) {
    Serial.println("Invalid response length"); http.end(); return;
  }
  WiFiClient* stream = http.getStreamPtr();
  Serial.println("Playing reply");
  uint8_t input[FRAMES_PER_BLOCK * 2];
  while (remaining > 0) {
    size_t count = min((int)sizeof(input), remaining);
    size_t got = stream->readBytes(input, count);
    if (got != count || got % 2) { Serial.println("Incomplete audio response"); break; }
    memset(speakerFrames, 0, sizeof(speakerFrames));
    for (size_t i = 0; i < got / 2; ++i) {
      int16_t sample = (int16_t)((uint16_t)input[2*i] | ((uint16_t)input[2*i+1] << 8));
      speakerFrames[2*i] = (int32_t)sample * 65536;
      speakerFrames[2*i+1] = (int32_t)sample * 65536;
    }
    writeSpeakerBlock();
    remaining -= got;
  }
  writeSilence();
  http.end();
  Serial.println("Ready");
}

void loop() {
  static bool buttonWasPressed = false;
  static uint32_t lastMicPrintMs = 0;

  const bool buttonPressed = digitalRead(TALK_BUTTON) == LOW;
  static size_t recorded = 0;

  // Keep the transmit DMA queue supplied with zeros. Without this, some
  // MAX98357A boards can repeat the final tone buffer after an I2S underrun.
  writeSilence();

  if (buttonPressed && !buttonWasPressed) {
    Serial.println("Recording started");
    playTone(880.0f, 70);
    recorded = 0;
  } else if (!buttonPressed && buttonWasPressed) {
    Serial.println("Recording stopped");
    if (recorded >= 1600) sendRecording(recorded);
    else Serial.println("Recording too short");
  }
  buttonWasPressed = buttonPressed;

  const int32_t peak = readMicPeak();
  if (buttonPressed) {
    for (int i = 0; i < FRAMES_PER_BLOCK && recorded < MAX_RECORD_SAMPLES; ++i) {
      recording[recorded++] = (int16_t)(microphoneFrames[i * 2] >> 16);
    }
  }
  if (buttonPressed && millis() - lastMicPrintMs >= 250) {
    printMicLevel(peak);
    lastMicPrintMs = millis();
  }
}
