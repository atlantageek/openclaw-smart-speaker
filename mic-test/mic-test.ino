#include <Arduino.h>
#include <driver/i2s_std.h>

constexpr gpio_num_t MIC_BCLK = GPIO_NUM_16;
constexpr gpio_num_t MIC_WS   = GPIO_NUM_17;
constexpr gpio_num_t MIC_SD   = GPIO_NUM_15;

constexpr uint32_t SAMPLE_RATE = 16000;
constexpr int FRAMES = 128;

i2s_chan_handle_t micChannel = nullptr;
int32_t micFrames[FRAMES * 2];

uint32_t lastPrint = 0;
int32_t runningPeak = 0;

void setup() {
  Serial.begin(115200);
  delay(1500);
  Serial.println("INMP441 microphone test starting");

  i2s_chan_config_t channelConfig =
      I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);

  ESP_ERROR_CHECK(
      i2s_new_channel(&channelConfig, nullptr, &micChannel)
  );

  i2s_std_config_t micConfig = {
    .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SAMPLE_RATE),
    .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
      I2S_DATA_BIT_WIDTH_32BIT,
      I2S_SLOT_MODE_STEREO
    ),
    .gpio_cfg = {
      .mclk = I2S_GPIO_UNUSED,
      .bclk = MIC_BCLK,
      .ws = MIC_WS,
      .dout = I2S_GPIO_UNUSED,
      .din = MIC_SD,
      .invert_flags = {
        .mclk_inv = false,
        .bclk_inv = false,
        .ws_inv = false,
      },
    },
  };

  ESP_ERROR_CHECK(
      i2s_channel_init_std_mode(micChannel, &micConfig)
  );
  ESP_ERROR_CHECK(i2s_channel_enable(micChannel));
  Serial.println("Speak or clap near the microphone.");
}

void loop() {
  size_t bytesRead = 0;
  ESP_ERROR_CHECK(
      i2s_channel_read(
        micChannel, micFrames, sizeof(micFrames),
        &bytesRead, portMAX_DELAY
      )
  );

  int frameCount = bytesRead / (sizeof(int32_t) * 2);

  for (int i = 0; i < frameCount; i++) {
    int32_t value = micFrames[i * 2] >> 8;
    int32_t magnitude = value < 0 ? -value : value;
    if (magnitude > runningPeak) {
      runningPeak = magnitude;
    }
  }

  if (millis() - lastPrint >= 500) {
    int bars = map(
      constrain(runningPeak, 0, 2000000),
      0, 2000000, 0, 40
    );

    Serial.print("Peak: ");
    Serial.print(runningPeak);
    Serial.print("  ");
    for (int i = 0; i < bars; i++) Serial.print('#');
    Serial.println();

    runningPeak = 0;
    lastPrint = millis();
  }
}

