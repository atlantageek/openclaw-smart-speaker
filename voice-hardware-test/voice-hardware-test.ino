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
  - Press / release: short feedback tone.

  This intentionally has no Wi-Fi or OpenClaw credentials yet. It is the
  verified hardware base for the later network voice-client sketch.
*/

#include <Arduino.h>
#include <driver/i2s_std.h>
#include <math.h>

constexpr gpio_num_t I2S_BCLK = GPIO_NUM_16;
constexpr gpio_num_t I2S_WS   = GPIO_NUM_17;
constexpr gpio_num_t MIC_DIN  = GPIO_NUM_15;
constexpr gpio_num_t AMP_DOUT = GPIO_NUM_18;
constexpr int TALK_BUTTON = 4;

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

void setup() {
  Serial.begin(115200);
  delay(1500);
  Serial.println("ESP32-S3 voice hardware test starting");

  pinMode(TALK_BUTTON, INPUT_PULLUP);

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
  playTone(660.0f, 100);
  delay(70);
  playTone(880.0f, 100);
}

void loop() {
  static bool buttonWasPressed = false;
  static uint32_t lastMicPrintMs = 0;

  const bool buttonPressed = digitalRead(TALK_BUTTON) == LOW;

  // Keep the transmit DMA queue supplied with zeros. Without this, some
  // MAX98357A boards can repeat the final tone buffer after an I2S underrun.
  writeSilence();

  if (buttonPressed && !buttonWasPressed) {
    Serial.println("Recording started");
    playTone(880.0f, 70);
  } else if (!buttonPressed && buttonWasPressed) {
    Serial.println("Recording stopped");
    playTone(550.0f, 70);
  }
  buttonWasPressed = buttonPressed;

  const int32_t peak = readMicPeak();
  if (buttonPressed && millis() - lastMicPrintMs >= 250) {
    printMicLevel(peak);
    lastMicPrintMs = millis();
  }
}
