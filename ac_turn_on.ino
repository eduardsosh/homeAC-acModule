#include <Arduino.h>
#include "led_status.h"
#include <IRremoteESP8266.h>
#include <IRsend.h>
#include <ir_Panasonic.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>

extern PubSubClient client;

const uint16_t kIrLed = 4;
IRPanasonicAc32 ac(kIrLed);
IRPanasonicAc acFull(kIrLed);  // full protocol: explicit on/off + timer

bool gWasConnected = false;  // tracks the link so we act once per drop

void setup() {
  Serial.begin(115200);
  ledInit();
  buttonInit();
  photoInit();
  ac.begin();
  acFull.begin();
  loadAcState();          // restore last-known AC power belief from NVS (sets AC LED)
  connectWiFi();
  connectMQTT();
  gWasConnected = true;
}

void loop() {
  bool linkUp = (WiFi.status() == WL_CONNECTED) && client.connected();
  if (!linkUp) {
    if (gWasConnected) {    // edge: we just lost the link
      ensureAcOff();        // safety — don't leave the AC running uncontrolled
      gWasConnected = false;
    }
    ledBlink(3, 200, 200);  // 3 slow blinks = lost connection
    if (WiFi.status() != WL_CONNECTED) connectWiFi();
    connectMQTT();          // blocks until reconnected
    gWasConnected = true;
  }
  client.loop();
  buttonUpdate();
  photoUpdate();
  ledUpdate();
}
