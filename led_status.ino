#include "led_status.h"

const int LED_PIN    = 2;   // status LED (connection / command / error)
const int AC_LED_PIN = 18;  // AC-power LED: solid on = AC believed ON

static LedState _state   = LED_ERROR;
static unsigned long _timer = 0;
static uint8_t _flashes  = 0;
static bool _on          = false;

void ledInit() {
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);
  pinMode(AC_LED_PIN, OUTPUT);
  digitalWrite(AC_LED_PIN, LOW);
}

// Drive the AC-power LED to mirror the believed power state. Called from
// saveAcPower()/loadAcState() so the LED always tracks gAcPowerOn.
void acLedSet(bool on) {
  digitalWrite(AC_LED_PIN, on ? HIGH : LOW);
}

void ledSetState(LedState s) {
  _state   = s;
  _timer   = millis();
  _flashes = 0;
  _on      = (s == LED_CONNECTED || s == LED_ERROR);
  digitalWrite(LED_PIN, _on ? HIGH : LOW);
}

void ledUpdate() {
  unsigned long now = millis();
  if (_state == LED_COMMAND) {
    // 5 rapid flashes at 50 ms, then back to solid on
    if (now - _timer >= 50) {
      _timer = now;
      _on = !_on;
      digitalWrite(LED_PIN, _on ? HIGH : LOW);
      if (!_on) _flashes++;
      if (_flashes >= 5) ledSetState(LED_CONNECTED);
    }
  } else if (_state == LED_ERROR) {
    // slow 1 Hz blink
    if (now - _timer >= 500) {
      _timer = now;
      _on = !_on;
      digitalWrite(LED_PIN, _on ? HIGH : LOW);
    }
  }
  // LED_CONNECTED: solid on, nothing to do
}

// Blocking blink helper used during connection phase
void ledBlink(int n, int onMs, int offMs) {
  for (int i = 0; i < n; i++) {
    digitalWrite(LED_PIN, HIGH); delay(onMs);
    digitalWrite(LED_PIN, LOW);  delay(offMs);
  }
}
