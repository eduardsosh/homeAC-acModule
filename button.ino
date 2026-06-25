// Manual toggle button: wired GPIO 5 -> button -> GND, so it reads HIGH when
// released (internal pull-up) and LOW when pressed (active-low). A debounced
// press fires toggleAcPower() in networking.ino — works even when offline.

const int BUTTON_PIN = 5;
const unsigned long kBtnDebounceMs = 50;

static int _btnReading       = HIGH;  // last raw read (for change detection)
static int _btnStable        = HIGH;  // current debounced level
static unsigned long _btnChanged = 0; // when the raw read last changed

void buttonInit() {
  pinMode(BUTTON_PIN, INPUT_PULLUP);
}

// Call frequently from loop(). Detects a clean press edge and toggles the AC.
void buttonUpdate() {
  int reading = digitalRead(BUTTON_PIN);
  if (reading != _btnReading) {     // raw level moved; restart debounce window
    _btnReading = reading;
    _btnChanged = millis();
  }
  if (millis() - _btnChanged >= kBtnDebounceMs && reading != _btnStable) {
    _btnStable = reading;
    if (_btnStable == LOW) toggleAcPower();  // act on press, not release
  }
}
