// Photoresistor (LDR) over the AC's front-panel indicator LED: reads the AC's
// *true* power state and corrects the tracked belief (gAcPowerOn) when they
// disagree — e.g. after the AC was operated by the physical remote, or after a
// power loss left the belief stale.
//
// Wiring (voltage divider): 3.3V -> LDR -> node -> 10k -> GND, node -> GPIO 34.
// Brighter light (indicator lit) => higher ADC reading. GPIO 34 is input-only
// ADC1, so it reads correctly while WiFi is connected (ADC2 does not).
//
// It corrects belief via saveAcPower() — the same no-IR path as an MQTT "resync"
// — so it never sends IR and can't fight an in-flight command; it only nudges
// the belief toward observed reality and publishes the correction.

#define PHOTO_DEBUG 0                 // set to 1 to log raw ADC values for re-calibration

const int PHOTO_PIN = 34;            // ADC1, input-only

// Hysteresis band (calibrated: indicator ON ~650, OFF ~0). A reading is only
// classified once it clears a threshold; the 100..400 dead zone is treated as
// ambiguous and ignored, so noise near one edge can't cause flapping.
const int PHOTO_ON_THRESHOLD  = 400; // >= this => sensed ON
const int PHOTO_OFF_THRESHOLD = 100; // <= this => sensed OFF

const unsigned long kPhotoSampleMs = 500;   // how often to sample
const unsigned long kPhotoStableMs = 3000;  // classified state must hold this long
                                            // before we trust it (rides out the AC's
                                            // response lag after a toggle)
const int kPhotoSamples = 16;        // averaged per sample to cut noise

static unsigned long _photoLast  = 0;     // last sample time
static bool _photoCandidate      = false; // most recent classified state
static bool _photoCandidateValid = false; // have we classified anything yet?
static unsigned long _photoSince = 0;     // when _photoCandidate first appeared

void photoInit() {
  pinMode(PHOTO_PIN, INPUT);          // input-only pin; explicit for clarity
  analogReadResolution(12);           // 0..4095
}

// Averaged read of the divider node. 0..4095; higher = brighter.
int photoRead() {
  long sum = 0;
  for (int i = 0; i < kPhotoSamples; i++) sum += analogRead(PHOTO_PIN);
  return (int)(sum / kPhotoSamples);
}

// Call frequently from loop(). Samples the LDR, classifies on/off with
// hysteresis, and — once a state has held steady for kPhotoStableMs — resyncs
// the belief if it disagrees with what we see.
void photoUpdate() {
  if (millis() - _photoLast < kPhotoSampleMs) return;
  _photoLast = millis();

  int v = photoRead();
#if PHOTO_DEBUG
  Serial.print("photo: ");
  Serial.println(v);
#endif

  bool sensed;
  if      (v >= PHOTO_ON_THRESHOLD)  sensed = true;
  else if (v <= PHOTO_OFF_THRESHOLD) sensed = false;
  else return;                        // dead zone: ambiguous, ignore this sample

  // Restart the stability window whenever the classified state changes.
  if (!_photoCandidateValid || sensed != _photoCandidate) {
    _photoCandidate      = sensed;
    _photoCandidateValid = true;
    _photoSince          = millis();
    return;
  }

  if (millis() - _photoSince < kPhotoStableMs) return;  // not stable long enough yet

  // Stable, confident reading. Correct the belief if it disagrees (no-op when
  // it already matches, so this doesn't spam).
  if (sensed != gAcPowerOn) {
    saveAcPower(sensed);              // resync belief + AC LED, no IR sent
    Serial.println("Photo resync -> AC " + String(sensed ? "ON" : "OFF"));
    publishStatus(false, true);      // not a toggle; tell subscribers (retained)
  }
}
