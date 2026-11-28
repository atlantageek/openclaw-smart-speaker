#include <Arduino.h>
#include <driver/i2s_std.h>
#include <math.h>

constexpr gpio_num_t I2S_BCLK = GPIO_NUM_16;
constexpr gpio_num_t I2S_WS   = GPIO_NUM_17;
constexpr gpio_num_t I2S_DOUT = GPIO_NUM_18;

constexpr uint32_t SAMPLE_RATE = 16000;
constexpr int FRAMES = 128;
constexpr float FREQUENCY = 440.0f;

i2s_chan_handle_t speakerChannel = nullptr;
int32_t speakerFrames[FRAMES * 2];
float phase = 0.0f;

void setup() {
  Serial.begin(115200);
  delay(1500);
  Serial.println("Speaker test starting");

  i2s_chan_config_t channelConfig =
      I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);

  ESP_ERROR_CHECK(
      i2s_new_channel(&channelConfig, &speakerChannel, nullptr)
  );

  i2s_std_config_t speakerConfig = {
    .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SAMPLE_RATE),
    .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
      I2S_DATA_BIT_WIDTH_32BIT,
      I2S_SLOT_MODE_STEREO
    ),
    .gpio_cfg = {
      .mclk = I2S_GPIO_UNUSED,
      .bclk = I2S_BCLK,
      .ws = I2S_WS,
      .dout = I2S_DOUT,
      .din = I2S_GPIO_UNUSED,
      .invert_flags = {
        .mclk_inv = false,
        .bclk_inv = false,
        .ws_inv = false,
      },
    },
  };

  ESP_ERROR_CHECK(
      i2s_channel_init_std_mode(speakerChannel, &speakerConfig)
  );
  ESP_ERROR_CHECK(i2s_channel_enable(speakerChannel));
  Serial.println("Playing a 440 Hz tone");
}

void loop() {
  const float phaseStep =
      2.0f * PI * FREQUENCY / SAMPLE_RATE;

  for (int i = 0; i < FRAMES; i++) {
    int32_t sample =
        static_cast<int32_t>(sinf(phase) * 7000.0f) * 65536;

    speakerFrames[i * 2] = sample;
    speakerFrames[i * 2 + 1] = sample;
    phase += phaseStep;

    if (phase >= 2.0f * PI) {
      phase -= 2.0f * PI;
    }
  }

  size_t bytesWritten = 0;
  ESP_ERROR_CHECK(
      i2s_channel_write(
        speakerChannel, speakerFrames, sizeof(speakerFrames),
        &bytesWritten, portMAX_DELAY
      )
  );
}

