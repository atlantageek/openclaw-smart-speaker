constexpr int TALK_BUTTON = 4;
bool previousState = HIGH;

void setup() {
  Serial.begin(115200);
  delay(1500);
  pinMode(TALK_BUTTON, INPUT_PULLUP);
  Serial.println("Button test ready");
}

void loop() {
  bool currentState = digitalRead(TALK_BUTTON);

  if (currentState != previousState) {
    delay(30);  // Basic debounce
    currentState = digitalRead(TALK_BUTTON);

    if (currentState != previousState) {
      if (currentState == LOW) {
        Serial.println("BUTTON PRESSED");
      } else {
        Serial.println("BUTTON RELEASED");
      }
      previousState = currentState;
    }
  }
}

