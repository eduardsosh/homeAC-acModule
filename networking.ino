#include <WiFi.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>

// --- Config ---
// WiFi credentials and broker IP live in secrets.h (git-ignored).
// Copy secrets.example.h to secrets.h and fill in your values.
#include "secrets.h"
const char* ssid       = WIFI_SSID;
const char* password   = WIFI_PASSWORD;
const char* mqttServer = MQTT_SERVER;
const int   mqttPort   = 1883;
const char* clientId   = "ESP32-AC-CTRL";

const char* subTopic  = "ac/command";  // laptop → ESP32
const char* pubTopic  = "ac/status";   // ESP32 → laptop
const char* testTopic = "ac/test";     // experiment: full protocol, explicit on/off

// ESP32 liveness (retained, so a late subscriber sees last known state):
//   ac/lwt — "online" published on MQTT connect; the broker publishes the Last Will
//            "offline" if this ESP32 drops off (crash / power loss / WiFi loss).
const char* lwtTopic  = "ac/lwt";

WiFiClient espClient;
PubSubClient client(espClient);

extern IRPanasonicAc32 ac;
extern IRPanasonicAc acFull;

// --- AC power state ---------------------------------------------------------
// The AC32 has no explicit on/off — only a toggle bit — so the ESP32 can never
// *read* the AC's power state. Instead we track what we believe it to be and
// persist that belief in NVS (Preferences), so it survives reboots/power loss.
// Every IR power change updates this belief; deterministic on/off is then
// achieved by sending a toggle only when the desired state differs from it.
Preferences prefs;
bool gAcPowerOn = false;  // ESP32's belief about whether the AC is running

// Load the last-known power belief from NVS. Call once at boot.
void loadAcState() {
  prefs.begin("acstate", false);            // namespace, read-write; stays open
  gAcPowerOn = prefs.getBool("power", false);
  acLedSet(gAcPowerOn);                      // reflect restored belief on the AC LED
  Serial.println("Restored AC power belief: " + String(gAcPowerOn ? "ON" : "OFF"));
}

// Update the believed power state and persist it (only writes NVS on change, to
// avoid needless flash wear).
void saveAcPower(bool on) {
  if (on != gAcPowerOn) prefs.putBool("power", on);
  gAcPowerOn = on;
  acLedSet(gAcPowerOn);                      // keep the AC LED in sync with the belief
}

// Reverse maps so status reports the AC32 object's actual mode/fan as strings.
static const char* modeStr(uint8_t m) {
  switch (m) {
    case kPanasonicAc32Cool: return "cool";
    case kPanasonicAc32Heat: return "heat";
    case kPanasonicAc32Dry:  return "dry";
    case kPanasonicAc32Fan:  return "fan";
    case kPanasonicAc32Auto: return "auto";
    default:                 return "unknown";
  }
}
static const char* fanStr(uint8_t f) {
  switch (f) {
    case kPanasonicAc32FanAuto: return "auto";
    case kPanasonicAc32FanMin:  return "min";
    case kPanasonicAc32FanLow:  return "low";
    case kPanasonicAc32FanMed:  return "med";
    case kPanasonicAc32FanHigh: return "high";
    case kPanasonicAc32FanMax:  return "max";
    default:                    return "unknown";
  }
}

// Publish the current believed state to ac/status. Retained so a late subscriber
// (e.g. a dashboard) immediately sees the last known power/temp/mode/fan.
void publishStatus(bool toggled, bool retained) {
  JsonDocument status;
  status["power"]         = gAcPowerOn;
  status["temp"]          = ac.getTemp();
  status["mode"]          = modeStr(ac.getMode());
  status["fan"]           = fanStr(ac.getFan());
  status["power_toggled"] = toggled;

  char buf[256];
  serializeJson(status, buf);
  client.publish(pubTopic, buf, retained);
}

// Safety: make sure the AC is OFF. Fires a toggle (IR is local, no network
// needed) only if we currently believe it to be on. Called when the link drops.
void ensureAcOff() {
  if (!gAcPowerOn) return;
  ac.setPowerToggle(true);
  ac.send();
  ac.setPowerToggle(false);
  saveAcPower(false);
  Serial.println("Link lost -> AC toggled OFF");
}

// Manual toggle from the physical push button: fire an IR toggle, flip the
// belief, persist it, and publish status. Works offline (IR is local); the
// publish is simply a no-op if MQTT isn't connected.
void toggleAcPower() {
  ledSetState(LED_COMMAND);       // status LED feedback (5 rapid flashes)
  ac.setPowerToggle(true);
  ac.send();
  ac.setPowerToggle(false);
  saveAcPower(!gAcPowerOn);        // belief flips; also updates the AC LED
  Serial.println("Button -> AC toggled " + String(gAcPowerOn ? "ON" : "OFF"));
  publishStatus(true, true);
}

// Maps "dke"/"jke"/etc to the library enum. Returns kPanasonicUnknown on no match.
static panasonic_ac_remote_model_t parseModel(const char* s) {
  if (!s) return kPanasonicUnknown;
  String m = String(s);
  m.toLowerCase();
  if (m == "lke") return kPanasonicLke;
  if (m == "nke") return kPanasonicNke;
  if (m == "dke") return kPanasonicDke;
  if (m == "jke") return kPanasonicJke;
  if (m == "ckp") return kPanasonicCkp;
  if (m == "rkr") return kPanasonicRkr;
  return kPanasonicUnknown;
}

// ac/test — full protocol, explicit on/off.
// Payload: { "model":"dke", "power":true, "temp":22, "mode":"cool", "fan":"auto" }
// model defaults to "dke" if omitted.
static void handleTestCommand(JsonDocument& doc) {
  panasonic_ac_remote_model_t model = parseModel(doc["model"] | "dke");
  if (model == kPanasonicUnknown) {
    Serial.println("Unknown model, defaulting to DKE");
    model = kPanasonicDke;
  }
  acFull.setModel(model);

  if (doc["power"].is<bool>())
    acFull.setPower(doc["power"].as<bool>());

  if (doc["temp"].is<int>())
    acFull.setTemp(doc["temp"].as<uint8_t>());

  if (doc["mode"].is<const char*>()) {
    String mode = doc["mode"].as<String>();
    if      (mode == "cool") acFull.setMode(kPanasonicAcCool);
    else if (mode == "heat") acFull.setMode(kPanasonicAcHeat);
    else if (mode == "dry")  acFull.setMode(kPanasonicAcDry);
    else if (mode == "fan")  acFull.setMode(kPanasonicAcFan);
    else if (mode == "auto") acFull.setMode(kPanasonicAcAuto);
  }

  if (doc["fan"].is<const char*>()) {
    String fan = doc["fan"].as<String>();
    if      (fan == "auto") acFull.setFan(kPanasonicAcFanAuto);
    else if (fan == "min")  acFull.setFan(kPanasonicAcFanMin);
    else if (fan == "low")  acFull.setFan(kPanasonicAcFanLow);
    else if (fan == "med")  acFull.setFan(kPanasonicAcFanMed);
    else if (fan == "high") acFull.setFan(kPanasonicAcFanHigh);
    else if (fan == "max")  acFull.setFan(kPanasonicAcFanMax);
  }

  acFull.send();
  Serial.println("IR test sent: " + String(acFull.toString().c_str()));

  // The full protocol sets power explicitly, so keep our belief (and the
  // disconnect-off safety) in sync with what we just commanded.
  if (doc["power"].is<bool>())
    saveAcPower(doc["power"].as<bool>());

  JsonDocument status;
  status["model"]  = doc["model"] | "dke";
  status["power"]  = doc["power"] | false;
  status["temp"]   = acFull.getTemp();
  status["mode"]   = doc["mode"] | "unchanged";
  status["fan"]    = doc["fan"]  | "unchanged";

  char buf[256];
  serializeJson(status, buf);
  client.publish("ac/test/status", buf);
}

void onMessage(char* topic, byte* payload, unsigned int length) {
  JsonDocument doc;
  if (deserializeJson(doc, payload, length)) {
    Serial.println("Bad JSON");
    ledSetState(LED_ERROR);
    return;
  }

  if (strcmp(topic, testTopic) == 0) {
    ledSetState(LED_COMMAND);
    handleTestCommand(doc);
    return;
  }

  ledSetState(LED_COMMAND);

  // resync: correct the ESP32's belief about power WITHOUT sending IR. Use after
  // operating the AC with the physical remote, so our belief matches reality.
  if (doc["resync"].is<bool>())
    saveAcPower(doc["resync"].as<bool>());

  if (doc["temp"].is<int>())
    ac.setTemp(doc["temp"].as<uint8_t>());

  if (doc["mode"].is<const char*>()) {
    String mode = doc["mode"].as<String>();
    if      (mode == "cool") ac.setMode(kPanasonicAc32Cool);
    else if (mode == "heat") ac.setMode(kPanasonicAc32Heat);
    else if (mode == "dry")  ac.setMode(kPanasonicAc32Dry);
    else if (mode == "fan")  ac.setMode(kPanasonicAc32Fan);
    else if (mode == "auto") ac.setMode(kPanasonicAc32Auto);
  }

  if (doc["fan"].is<const char*>()) {
    String fan = doc["fan"].as<String>();
    if      (fan == "auto") ac.setFan(kPanasonicAc32FanAuto);
    else if (fan == "min")  ac.setFan(kPanasonicAc32FanMin);
    else if (fan == "low")  ac.setFan(kPanasonicAc32FanLow);
    else if (fan == "med")  ac.setFan(kPanasonicAc32FanMed);
    else if (fan == "high") ac.setFan(kPanasonicAc32FanHigh);
    else if (fan == "max")  ac.setFan(kPanasonicAc32FanMax);
  }

  // power = desired state (true=on, false=off). The AC32 only has a toggle bit,
  // so send a toggle ONLY when the desired state differs from our belief. Always
  // set the bit explicitly so a stale toggle from a prior frame can't leak through.
  bool toggled = false;
  if (doc["power"].is<bool>())
    toggled = (doc["power"].as<bool>() != gAcPowerOn);
  ac.setPowerToggle(toggled);

  ac.send();
  Serial.println("IR sent: " + String(ac.toString().c_str()));

  if (toggled) saveAcPower(!gAcPowerOn);  // belief flips to the desired state

  publishStatus(toggled, true);
}

void connectWiFi() {
  WiFi.begin(ssid, password);
  Serial.print("Connecting to WiFi");
  while (WiFi.status() != WL_CONNECTED) {
    ledBlink(1, 250, 250);  // slow single blink per attempt
    Serial.print(".");
  }
  ledBlink(3, 100, 100);  // 3 quick flashes = WiFi OK
  Serial.println("\nConnected! IP: " + WiFi.localIP().toString());
}

void connectMQTT() {
  client.setServer(mqttServer, mqttPort);
  client.setCallback(onMessage);

  while (!client.connected()) {
    Serial.print("Connecting to MQTT...");
    ledBlink(2, 150, 150);  // double blink per attempt
    // Register the Last Will: if this TCP session dies ungracefully, the broker
    // publishes "offline" (retained) to lwtTopic on our behalf.
    // Args: clientId, willTopic, willQoS, willRetain, willMessage.
    if (client.connect(clientId, lwtTopic, 0, true, "offline")) {
      Serial.println("connected!");
      client.publish(lwtTopic, "online", true);  // announce we're up (retained)
      client.subscribe(subTopic);
      client.subscribe(testTopic);
      publishStatus(false, true);  // re-assert last known state (retained)
      ledSetState(LED_CONNECTED);
    } else {
      Serial.print("failed, rc=");
      Serial.println(client.state());
      delay(1400);  // ~2 s total with the blinks above
    }
  }
}
