/*****************************************************************
  AquaPulse: Smart Aquarium Monitoring and Care Alert
  CBS 2383 mini project - ESP32 simulated in Wokwi

  One ESP32 program that feeds TWO dashboards:
    1) Blynk Cloud dashboard
    2) AquaPulse web dashboard (index.html) through MQTT on EMQX Cloud

  The SYSTEM decides which care task is next and runs 24/7:
    - AUTO mode ON : due tasks start by themselves
    - AUTO mode OFF: the system only alerts, Start Care does the task
    - Start Care always runs the task the system picks
  The 12 songs are shuffled across all 5 tasks (no repeats until all
  12 have played). The web dashboard plays the song chosen here.
*****************************************************************/
#define BLYNK_TEMPLATE_ID   "YOUR_TEMPLATE_ID"
#define BLYNK_TEMPLATE_NAME "AquaPulse"      // must match the template name in Blynk
#define BLYNK_AUTH_TOKEN    "YOUR_AUTH_TOKEN"
#define BLYNK_PRINT Serial

#include <WiFi.h>
#include <WiFiClientSecure.h>
// Blynk connection type. Leave this line commented out if Blynk will not connect in Wokwi.
// Remove the two slashes to use Blynk over TLS (port 443) once everything else works.
// #define USE_BLYNK_TLS
#ifdef USE_BLYNK_TLS
  #include <BlynkSimpleEsp32_SSL.h>
#else
  #include <BlynkSimpleEsp32.h>
#endif
#include <PubSubClient.h>
#include <ESP32Servo.h>
#include <LiquidCrystal_I2C.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <Adafruit_NeoPixel.h>
#include <time.h>

// ---------- MQTT (AquaPulse web dashboard) ----------
const char* MQTT_HOST = "j04612ee.ala.asia-southeast1.emqxsl.com";
const int   MQTT_PORT = 8883;
const char* MQTT_USER = "esp32";
const char* MQTT_PASS = "YOUR_MQTT_PASSWORD";
const char* TOPIC_STATUS   = "aquarium/status";
const char* TOPIC_FEEDER   = "aquarium/status/feeder";
const char* TOPIC_SECURITY = "aquarium/security";
const char* TOPIC_CMD      = "aquarium/cmd/#";

// ---------- Pins (match diagram.json) ----------
#define DS18B20_PIN 4
#define PH_PIN      35
#define TURB_PIN    32
#define TRIG_PIN    27
#define ECHO_PIN    26
#define BTN_PIN     15
#define SERVO_PIN   18
#define BUZZER_PIN  19
#define RELAY_PIN   23
#define RING_PIN    16
#define HEATER_PIN  13   // red LED
#define FAN_PIN     14   // blue LED
#define NUM_PIXELS  16

// Change RELAY_ON to LOW if your simulated relay looks reversed
#define RELAY_ON  HIGH
#define RELAY_OFF LOW

// ---------- Simulated clock ----------
// Demo speed: 1 real second = 30 simulated minutes, so a whole care cycle
// fits in a few minutes. For REAL 24-hour use on a real ESP32 set this to
// (1.0 / 60.0), meaning 1 simulated minute = 1 real minute.
const double SIM_MIN_PER_SEC     = 30.0;
const double SENSOR_COOLDOWN_MIN = 1440.0;   // a sensor-triggered task can repeat after 24 h
double simNow() { return millis() / 1000.0 * SIM_MIN_PER_SEC; }

// Dates come from internet time (NTP). 8 * 3600 = UTC+8 (Malaysia).
// Change it for another time zone.
const long GMT_OFFSET_SEC = 8 * 3600;

// ---------- Tank settings and limits (same as the web dashboard) ----------
const float TANK_DEPTH_CM = 20.0;  // sensor to empty tank bottom
const float FULL_GAP_CM   = 2.0;   // sensor to water when tank is full
const float TEMP_MIN_C    = 24.0;  // heater LED on below this
const float TEMP_MAX_C    = 28.0;  // fan LED on above this
const float PH_MIN        = 6.5;
const float PH_MAX        = 8.0;
const int   TURB_MAX      = 60;    // cloudy above this (%)
const int   LEVEL_MIN     = 40;    // low water below this (%)

char ssid[] = "Wokwi-GUEST";
char pass[] = "";

// ---------- Objects ----------
Servo feeder;
LiquidCrystal_I2C lcd(0x27, 16, 2);
OneWire oneWire(DS18B20_PIN);
DallasTemperature sensors(&oneWire);
Adafruit_NeoPixel ring(NUM_PIXELS, RING_PIN, NEO_GRB + NEO_KHZ800);
BlynkTimer timer;
WiFiClientSecure secureClient;
PubSubClient mqtt(secureClient);

// ---------- The 5 care tasks ----------
const int NUM_TASKS = 5;
const char* taskFull[NUM_TASKS] = {
  "Feeding", "Water Change", "Filter Maintenance",
  "Washing Glass & Decor", "Health Check & Water Test"
};
const char* taskMid[NUM_TASKS]  = {      // shorter, for Blynk labels
  "Feeding", "Water Change", "Filter Maint.", "Glass & Decor", "Health Check"
};
const char* taskLcd[NUM_TASKS]  = {
  "Feeding", "Water Change", "Filter Maint.", "Wash Glass+Decor", "Health Check"
};
const char* taskTiny[NUM_TASKS] = {
  "Feeding", "Water Chg", "Filter", "WashGlass", "Health"
};
// How often each task is needed, in minutes
const double taskEveryMin[NUM_TASKS] = {
  720,      // Feeding: twice daily (every 12 h)
  10080,    // Water Change: weekly
  20160,    // Filter Maintenance: every 2 weeks
  14400,    // Washing Glass & Decor: every 10 days
  1440      // Health Check & Water Test: daily
};
// pastel ring colour per task (R,G,B)
const uint8_t taskColor[NUM_TASKS][3] = {
  {255, 170, 200},   // Feeding: pink
  {200, 175, 255},   // Water Change: lavender
  {160, 255, 210},   // Filter: mint
  {160, 230, 255},   // Washing: aqua
  {255, 214, 165}    // Health Check: peach
};
double lastDoneMin[NUM_TASKS] = {0, 0, 0, 0, 0};
double lastForcedMin[NUM_TASKS] = {-1e9, -1e9, -1e9, -1e9, -1e9};   // when a sensor last triggered the task
bool dueAnnounced[NUM_TASKS]  = {false, false, false, false, false};

// ---------- The 12 songs (any song can play for any task) ----------
// Keep this ORDER the same as the SONGS list in index.html
const int NUM_SONGS = 12;
const char* songFull[NUM_SONGS] = {
  "ILLIT - Pop 🎉", "ILLIT - Not Cute Anymore 🥺",
  "LNGSHOT - Masterpiece 🤟🏻", "LNGSHOT - Bananas 🍌",
  "ENHYPEN - Moonstruck 🌙", "ENHYPEN - Bad For You 👎🏻",
  "CORTIS - JoyRide 🕹️", "CORTIS - MoneyMoneyMoney 🤑",
  "NewJeans - Ditto 🎧", "NewJeans - Super Shy 🙈",
  "BOYNEXTDOOR - But Sometimes 🌦️", "BOYNEXTDOOR - Dangerous ⚠️"
};
const char* songLcd[NUM_SONGS] = {
  "ILLIT:Pop🎉", "ILLIT:NotCuteAnymore🥺",
  "LNGSHOT:Masterpiece🤟🏻", "LNGSHOT:Bananas🍌",
  "ENHYPEN:Moonstruck🌙", "ENHYPEN:BadForYou👎🏻",
  "CORTIS:JoyRide🕹️", "CORTIS:MoneyMoneyMoney🤑",
  "NJeans:Ditto🎧", "NJeans:SuperShy🙈",
  "BND:ButSometimes🌦️", "BND:Dangerous⚠️"
};
// short 4-note jingle per song
const int tunes[NUM_SONGS][4] = {
  {523, 659, 784, 1047}, {587, 698, 880, 1175},
  {659, 784, 988, 1319}, {523, 622, 784, 1047},
  {440, 554, 659, 880},  {494, 587, 740, 988},
  {392, 523, 659, 784},  {440, 523, 698, 880},
  {494, 659, 831, 988},  {622, 784, 932, 1245},
  {523, 659, 880, 1047}, {330, 415, 494, 659}
};

// ---------- State ----------
bool taskRunning = false;
bool startRequested = false;
bool mqttFeedReq = false;
int  musicCmd = 0;                // from the web dashboard: 1 stop, 2 resume, 3 next, 4 shuffle on, 5 shuffle off
bool sessionOn = false;           // care music session: every step = a NEW song AND a NEW care task
bool autoAdvance = true;          // false = no automatic steps (Shuffle off on the dashboard)
int  sessionNext = 0;             // care task of the next step
unsigned long lastStepMs = 0;
int  curTaskIdx = -1;
const unsigned long STEP_MS = 40000UL;   // backup timer; normally the dashboard asks for "next" when its song ends
bool alarmTestReq = false;
bool alertActive = false;
bool pumpOn = false;
bool autoMode = true;              // Blynk V14 switch (default ON)
int alertLevel = 0;                // 0 ok, 1 warning, 2 critical
int pendingTask = -1;              // task that is due and waiting (alert-only mode)
String lastAlert = "";
String lastNextText = "";
int nextIdx = 0;                   // task shown as "next"
bool nextDue = false;
bool timeReady = false;            // true once NTP time has arrived
time_t baseEpoch = 0;              // real date/time when NTP arrived
double baseSimMin = 0;             // simulated minutes at that moment
String lastLcd0 = "";
unsigned long lastRotMs = 0;
int rotIdx = 0;

// what the web dashboard needs to play music
int taskSeq = 0;                   // +1 every time a care task starts
const char* curTaskName = "";
const char* curSongName = "";
int curSongId = -1;

// latest sensor values (used by the scheduler and the MQTT status)
float lastTemp = 26.0, lastPH = 7.0;
bool lastTempOk = true, lastLevelOk = true;
int lastTurb = 0, lastLevel = 100;
bool nowPlayingSet = false;   // false until the first care task of this run
bool curHeater = false, curFan = false;

// values last sent to Blynk (send only when changed, saves messages 24/7)
unsigned long lastSendMs = 0;
float sentTemp = -999, sentPH = -999;
int sentLevel = -1, sentTurb = -1, sentErr = -1, sentPump = -1, sentHeater = -1, sentFan = -1;

// MQTT helpers
unsigned long lastMqttTry = 0;
unsigned long alarmMutedUntil = 0;
bool mqttWarned = false;

// ---------- Helpers ----------
void sendFlag(int pin, int val, int &sent, bool force) {
  if (force || val != sent) {
    Blynk.virtualWrite(pin, val);
    sent = val;
  }
}

unsigned long lastBlynkTry = 0;
// Runs Blynk only when it is connected. If it is not, retry every 10 s without blocking MQTT.
void blynkTick() {
  if (Blynk.connected()) { Blynk.run(); return; }
  if (WiFi.status() != WL_CONNECTED) return;
  if (millis() - lastBlynkTry < 10000UL) return;
  lastBlynkTry = millis();
  Serial.print("Blynk... ");
  Serial.println(Blynk.connect(5000) ? "connected" : "failed (check token / template name)");
}

void waitMs(unsigned long ms) {
  unsigned long start = millis();
  while (millis() - start < ms) {
    blynkTick();
    if (mqtt.connected()) mqtt.loop();
    delay(10);
  }
}

void lcdLine(uint8_t row, const char* text) {
  // The LCD1602 cannot show emoji, so only plain ASCII characters are sent to it.
  char buf[17];
  int n = 0;
  for (const char* p = text; *p && n < 16; p++) {
    if ((uint8_t)*p >= 32 && (uint8_t)*p < 127) buf[n++] = *p;
  }
  while (n < 16) buf[n++] = ' ';
  buf[16] = 0;
  lcd.setCursor(0, row);
  lcd.print(buf);
}

void setRing(uint8_t r, uint8_t g, uint8_t b) {
  for (int i = 0; i < NUM_PIXELS; i++) ring.setPixelColor(i, ring.Color(r, g, b));
  ring.show();
}

void chase(uint8_t r, uint8_t g, uint8_t b) {
  ring.clear();
  for (int i = 0; i < NUM_PIXELS; i++) {
    ring.setPixelColor(i, ring.Color(r, g, b));
    ring.show();
    delay(35);
  }
}

void playTune(int idx) {
  for (int n = 0; n < 4; n++) {
    tone(BUZZER_PIN, tunes[idx][n], 150);
    delay(200);
  }
  noTone(BUZZER_PIN);
}

bool alarmMuted() { return (long)(alarmMutedUntil - millis()) > 0; }

void playAlarm() {                              // "Test alarm" from the web dashboard
  for (int i = 0; i < 3; i++) {
    tone(BUZZER_PIN, 1000, 180);
    delay(260);
  }
  noTone(BUZZER_PIN);
}

void setPump(bool on) {
  pumpOn = on;
  digitalWrite(RELAY_PIN, on ? RELAY_ON : RELAY_OFF);
  sendFlag(V8, on ? 1 : 0, sentPump, false);
}

// Shuffle bag: every song plays once before any song repeats,
// and the same song never plays twice in a row.
int songOrder[NUM_SONGS];
int songPos = NUM_SONGS;
int lastSong = -1;

int nextSong() {
  if (songPos >= NUM_SONGS) {
    for (int i = 0; i < NUM_SONGS; i++) songOrder[i] = i;
    for (int i = NUM_SONGS - 1; i > 0; i--) {
      int j = random(0, i + 1);
      int tmp = songOrder[i]; songOrder[i] = songOrder[j]; songOrder[j] = tmp;
    }
    if (songOrder[0] == lastSong) {
      int tmp = songOrder[0]; songOrder[0] = songOrder[1]; songOrder[1] = tmp;
    }
    songPos = 0;
  }
  lastSong = songOrder[songPos++];
  return lastSong;
}

String fmtDuration(double minutes) {
  if (minutes < 0) minutes = 0;
  int m = (int)minutes;
  if (m < 60) return String(m) + "m";
  int h = m / 60;
  if (h < 24) return String(h) + "h";
  return String(h / 24) + "d " + String(h % 24) + "h";
}

// ---------- Calendar helpers ----------
String fmtDate(double simMin) {            // e.g. "Tue 24 Nov 08:00"
  if (!timeReady) return "";
  time_t t = baseEpoch + (time_t)((simMin - baseSimMin) * 60.0);
  struct tm tmv;
  localtime_r(&t, &tmv);
  char buf[24];
  strftime(buf, sizeof(buf), "%a %d %b %H:%M", &tmv);
  return String(buf);
}

String fmtShortDate(double simMin) {       // "20:00" if today, otherwise "24/11"
  time_t t = baseEpoch + (time_t)((simMin - baseSimMin) * 60.0);
  time_t n = baseEpoch + (time_t)((simNow() - baseSimMin) * 60.0);
  struct tm a, b;
  localtime_r(&t, &a);
  localtime_r(&n, &b);
  char buf[12];
  if (a.tm_yday == b.tm_yday && a.tm_year == b.tm_year) strftime(buf, sizeof(buf), "%H:%M", &a);
  else strftime(buf, sizeof(buf), "%d/%m", &a);
  return String(buf);
}

String fmtShortDur(double minutes) {       // "45m", "7h", "3d"
  if (minutes < 0) minutes = 0;
  int m = (int)minutes;
  if (m < 60) return String(m) + "m";
  if (m < 1440) return String(m / 60) + "h";
  return String(m / 1440) + "d";
}

// LCD first line: the next task and when (the last letter is added later)
String lcdNextText() {
  if (pendingTask >= 0 && !autoMode) return String("DUE:") + taskTiny[pendingTask];
  if (nextDue) return String(taskTiny[nextIdx]) + " now";
  double dueMin = lastDoneMin[nextIdx] + taskEveryMin[nextIdx];
  String when = timeReady ? fmtShortDate(dueMin) : fmtShortDur(dueMin - simNow());
  return String(taskTiny[nextIdx]) + " " + when;
}

void printLcd0(const String &text) {       // last character: A = auto, M = alert only
  char line[17];
  snprintf(line, sizeof(line), "%-15.15s%c", text.c_str(), autoMode ? 'A' : 'M');
  lcdLine(0, line);
}

void showIdle() {
  String l0 = lcdNextText();
  lastLcd0 = l0;
  printLcd0(l0);
  if (alertLevel == 2)      setRing(255, 110, 110);  // coral red = critical
  else if (alertLevel == 1) setRing(255, 200, 120);  // soft amber = warning
  else if (pendingTask >= 0 && !autoMode)
    setRing(taskColor[pendingTask][0], taskColor[pendingTask][1], taskColor[pendingTask][2]);
  else                      setRing(255, 218, 193);  // soft peach = all good
}

// ---------- Sensors ----------
float readDistanceCm() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);
  long us = pulseIn(ECHO_PIN, HIGH, 30000);
  if (us == 0) return -1;                    // no echo = sensor problem
  return us * 0.0343 / 2.0;
}

int readLevelPct(bool &ok) {
  float d = readDistanceCm();
  if (d < 0) { ok = false; return 0; }
  ok = true;
  float pct = (TANK_DEPTH_CM - d) / (TANK_DEPTH_CM - FULL_GAP_CM) * 100.0;
  return constrain((int)pct, 0, 100);
}

float readPH()      { return analogRead(PH_PIN) * 14.0 / 4095.0; }
int readTurbidity() { return map(analogRead(TURB_PIN), 0, 4095, 0, 100); }

bool readTemperature(float &t) {
  sensors.requestTemperatures();
  t = sensors.getTempCByIndex(0);
  return (t != DEVICE_DISCONNECTED_C && t > -50 && t < 125);
}

// ---------- MQTT: status for the web dashboard ----------
void publishStatus() {
  if (!mqtt.connected()) return;
  char t[12], p[12], l[12];
  if (lastTempOk)  snprintf(t, sizeof(t), "%.1f", lastTemp); else strcpy(t, "null");
  snprintf(p, sizeof(p), "%.1f", lastPH);
  if (lastLevelOk) snprintf(l, sizeof(l), "%d", lastLevel);  else strcpy(l, "null");

  char buf[512];
  snprintf(buf, sizeof(buf),
    "{\"temp\":%s,\"ph\":%s,\"level\":%s,\"turbidity\":%d,"
    "\"heater\":%s,\"fan\":%s,\"pump\":%s,\"cloudy\":%s,\"state\":\"%s\","
    "\"task\":\"%s\",\"task_seq\":%d,\"song\":\"%s\",\"song_id\":%d,\"next_task\":\"%s\",\"music\":%s,\"auto\":%s}",
    t, p, l, lastTurb,
    curHeater ? "true" : "false", curFan ? "true" : "false", pumpOn ? "true" : "false",
    (lastTurb > TURB_MAX) ? "true" : "false",
    alertLevel == 2 ? "danger" : "normal",
    curTaskName, taskSeq, curSongName, curSongId, taskFull[nextIdx],
    sessionOn ? "true" : "false", autoAdvance ? "true" : "false");
  mqtt.publish(TOPIC_STATUS, buf);
}

void publishSecurity(const char* message, const char* detail) {
  if (!mqtt.connected()) return;
  char buf[200];
  snprintf(buf, sizeof(buf), "{\"message\":\"%s\",\"user\":\"%s\",\"source\":\"esp32\"}", message, detail);
  mqtt.publish(TOPIC_SECURITY, buf);
}

void onMqtt(char* topic, byte* payload, unsigned int len) {
  String t = topic;
  if (t == "aquarium/cmd/feed")            mqttFeedReq = true;
  else if (t == "aquarium/cmd/test_alarm") alarmTestReq = true;
  else if (t == "aquarium/cmd/mute")       alarmMutedUntil = millis() + 300000UL;   // mute 5 min
  else if (t == "aquarium/cmd/music") {     // Pause / Resume / Next song / Shuffle from the web dashboard
    char msg[16];
    unsigned int n = len < sizeof(msg) - 1 ? len : sizeof(msg) - 1;
    memcpy(msg, payload, n);
    msg[n] = 0;
    if      (!strcmp(msg, "stop"))        musicCmd = 1;
    else if (!strcmp(msg, "resume"))      musicCmd = 2;
    else if (!strcmp(msg, "next"))        musicCmd = 3;
    else if (!strcmp(msg, "shuffle_on"))  musicCmd = 4;
    else if (!strcmp(msg, "shuffle_off")) musicCmd = 5;
    else publishSecurity("Bad music command blocked", topic);
  }
  else publishSecurity("Unknown command blocked", topic);
}

void mqttConnect() {
  if (WiFi.status() != WL_CONNECTED) return;
  if (strncmp(MQTT_PASS, "PASTE_", 6) == 0) {      // password not filled in yet
    if (!mqttWarned) {
      mqttWarned = true;
      Serial.println("MQTT: paste the esp32 password into MQTT_PASS");
    }
    return;
  }
  Serial.print("MQTT... ");
  if (mqtt.connect("aquapulse-esp32", MQTT_USER, MQTT_PASS)) {
    Serial.println("connected");
    mqtt.subscribe(TOPIC_CMD);
    publishStatus();                              // the web dashboard gets data right away
  } else {
    Serial.print("failed rc=");
    Serial.println(mqtt.state());
  }
}

void mqttKeepAlive() {
  if (mqtt.connected()) { mqtt.loop(); return; }
  if (millis() - lastMqttTry < 5000UL) return;    // retry every 5 s
  lastMqttTry = millis();
  mqttConnect();
}

// ---------- Read sensors, alerts, equipment ----------
void sendSensors() {
  float temp = 0;
  bool tempOk = readTemperature(temp);
  float ph  = readPH();
  int turb  = readTurbidity();
  bool levelOk = true;
  int level = readLevelPct(levelOk);

  if (tempOk) lastTemp = temp;
  lastTempOk = tempOk;
  lastLevelOk = levelOk;
  lastPH = ph;
  lastTurb = turb;
  lastLevel = level;

  // Blynk: send changed values now, everything again every 30 s
  bool refresh = (millis() - lastSendMs > 30000UL);
  if (refresh) lastSendMs = millis();

  if (tempOk && (refresh || fabs(temp - sentTemp) >= 0.2)) { Blynk.virtualWrite(V2, temp); sentTemp = temp; }
  if (refresh || fabs(ph - sentPH) >= 0.1)                 { Blynk.virtualWrite(V5, ph);   sentPH = ph; }
  if (levelOk && (refresh || level != sentLevel))          { Blynk.virtualWrite(V3, level); sentLevel = level; }
  if (refresh || turb != sentTurb)                         { Blynk.virtualWrite(V6, turb);  sentTurb = turb; }
  sendFlag(V7, (tempOk && levelOk) ? 0 : 1, sentErr, refresh);

  // Equipment: heater and fan LEDs follow the temperature, pump follows cloudy water or low water
  curHeater = tempOk && temp < TEMP_MIN_C;
  curFan    = tempOk && temp > TEMP_MAX_C;
  digitalWrite(HEATER_PIN, curHeater ? HIGH : LOW);
  digitalWrite(FAN_PIN, curFan ? HIGH : LOW);
  if (!taskRunning) setPump((levelOk && level < LEVEL_MIN) || turb > TURB_MAX);
  sendFlag(V8, pumpOn ? 1 : 0, sentPump, refresh);
  sendFlag(V9, curHeater ? 1 : 0, sentHeater, refresh);
  sendFlag(V10, curFan ? 1 : 0, sentFan, refresh);

  // Alerts (first match wins). Levels follow the web dashboard:
  // critical = sensor errors and temperature / pH out of range, warning = low water, cloudy
  String alert = "";
  int lvl = 0;
  const char* evt = "";
  if (!tempOk)                                     { alert = "Temperature sensor error";  lvl = 2; evt = "sensor_error"; }
  else if (!levelOk)                               { alert = "Water level sensor error";  lvl = 2; evt = "sensor_error"; }
  else if (temp < TEMP_MIN_C || temp > TEMP_MAX_C) { alert = "Temperature out of range";  lvl = 2; evt = "water_quality"; }
  else if (ph < PH_MIN || ph > PH_MAX)             { alert = "pH out of range";           lvl = 2; evt = "water_quality"; }
  else if (level < LEVEL_MIN)                      { alert = "Water level low - top up!"; lvl = 1; evt = "low_water"; }
  else if (turb > TURB_MAX)                        { alert = "Water is cloudy - filter ON"; lvl = 1; evt = "water_quality"; }

  if (alert != lastAlert) {
    lastAlert = alert;
    alertLevel = lvl;
    alertActive = (lvl > 0);
    Blynk.virtualWrite(V11, lvl);
    Blynk.virtualWrite(V16, alertActive ? alert : String("All good - fish are happy"));
    Serial.println(alertActive ? alert : String("All good"));
    if (alertActive) Blynk.logEvent(evt, alert);
    if (!taskRunning) {
      if (alertActive && !alarmMuted()) tone(BUZZER_PIN, lvl == 2 ? 440 : 880, 300);
      showIdle();
    }
  }

  if (!taskRunning) {
    char line[17];
    if (tempOk && levelOk)  snprintf(line, sizeof(line), "%.0fC pH%.1f L%d%%", temp, ph, level);
    else if (!tempOk)       snprintf(line, sizeof(line), "Temp sensor err");
    else                    snprintf(line, sizeof(line), "Level sensor err");
    lcdLine(1, line);
  }
}

// ---------- The system decides: which task is next? ----------
// Which task does a sensor problem ask for? (-1 = none)
//   cloudy water -> Filter, low water -> Water Change,
//   sensor error / bad temperature / bad pH -> Health Check
int sensorForcedTask() {
  if (lastTurb > TURB_MAX)                                          return 2;
  if (lastLevelOk && lastLevel < LEVEL_MIN)                         return 1;
  if (!lastTempOk || !lastLevelOk ||
      lastTemp < TEMP_MIN_C || lastTemp > TEMP_MAX_C ||
      lastPH < PH_MIN || lastPH > PH_MAX)                           return 4;
  return -1;
}

// 1) A sensor problem comes first, but each one only once per cooldown,
//    so a problem that stays (for example pH too low) cannot lock Start Care.
// 2) Otherwise the most overdue scheduled task.
// 3) If nothing is due, the task that was done the longest time ago,
//    so repeated Start Care presses go through all 5 tasks in turn.
int pickTask(bool &due) {
  double now = simNow();

  int forced = sensorForcedTask();
  if (forced >= 0 && now - lastForcedMin[forced] > SENSOR_COOLDOWN_MIN) {
    due = true;
    return forced;
  }

  int best = -1;
  double bestRatio = 0;
  for (int i = 0; i < NUM_TASKS; i++) {
    double over = now - (lastDoneMin[i] + taskEveryMin[i]);
    if (over >= 0) {
      double ratio = over / taskEveryMin[i];
      if (best < 0 || ratio > bestRatio) { best = i; bestRatio = ratio; }
    }
  }
  if (best >= 0) { due = true; return best; }

  int oldest = 0;
  for (int i = 1; i < NUM_TASKS; i++) {
    if (lastDoneMin[i] < lastDoneMin[oldest]) oldest = i;
  }
  due = false;
  return oldest;
}

// ---------- Run one care task ----------
void runTask(int t) {
  if (taskRunning) return;
  taskRunning = true;

  if (sensorForcedTask() == t) lastForcedMin[t] = simNow();
  lastStepMs = millis();
  curTaskIdx = t;

  int songIdx = nextSong();
  taskSeq++;
  curTaskName = taskFull[t];
  curSongName = songFull[songIdx];
  curSongId = songIdx;

  lcdLine(0, taskLcd[t]);
  lcdLine(1, songLcd[songIdx]);
  playTune(songIdx);                            // 1) the buzzer sounds first (Wokwi)
  nowPlayingSet = true;
  Blynk.virtualWrite(V4, String(taskMid[t]) + " ~ " + songFull[songIdx]);   // 2) then Blynk
  publishStatus();                              // 3) then the web dashboard plays this song

  if (t == 0) feeder.write(90);                 // Feeding: open feeder
  if (t == 1 || t == 2) { setPump(true); publishStatus(); }   // Water change / filter: pump on, shown on both dashboards

  chase(taskColor[t][0], taskColor[t][1], taskColor[t][2]);

  if (t == 3) {                                 // Washing: servo wipes the glass
    for (int k = 0; k < 3; k++) {
      feeder.write(30);  waitMs(250);
      feeder.write(150); waitMs(250);
    }
  }

  String done = String(taskFull[t]) + " done";
  if (t == 4) {                                 // Health check: report the result
    bool healthy = (alertLevel == 0);
    lcdLine(1, healthy ? "Water & fish OK" : "Needs attention!");
    done += healthy ? " - all OK" : " - needs attention";
  }
  if (timeReady) done += String(" at ") + fmtDate(simNow());
  waitMs((t == 1 || t == 2) ? 6000 : 1200);     // the pump stays on long enough to be seen

  feeder.write(0);
  setPump(false);
  publishStatus();
  Blynk.virtualWrite(V1, 0);
  Blynk.logEvent("care_done", done);
  if (t == 0 && mqtt.connected()) mqtt.publish(TOPIC_FEEDER, "done");   // feeder confirmation

  lastDoneMin[t] = simNow();
  dueAnnounced[t] = false;
  pendingTask = -1;
  taskRunning = false;
  showIdle();
}

// Runs every second, 24/7
void schedulerTick() {
  if (taskRunning) return;

  if (!timeReady) {                             // wait for internet time (NTP)
    time_t n = time(nullptr);
    if (n > 1700000000) {
      timeReady = true;
      baseEpoch = n;
      baseSimMin = simNow();
      lastNextText = "";
    }
  }

  bool due = false;
  int t = pickTask(due);
  nextIdx = t;
  nextDue = due;
  pendingTask = due ? t : -1;

  if (due && !dueAnnounced[t]) {                // announce each due task once
    dueAnnounced[t] = true;
    String when = timeReady ? String(" (") + fmtDate(simNow()) + ")" : String("");
    Blynk.logEvent("task_due", String(taskFull[t]) + " is due" + when);
    if (!autoMode) {
      if (!alarmMuted()) tone(BUZZER_PIN, 988, 200);
      showIdle();
    }
  }

  if (due && autoMode && !sessionOn) {          // AUTO mode: system does it (not during a music session)
    runTask(t);
    return;
  }

  // "Next care task" label on Blynk, with the date
  double dueMin = lastDoneMin[t] + taskEveryMin[t];
  String text;
  if (due)            text = String(taskMid[t]) + " - due now";
  else if (timeReady) text = String(taskMid[t]) + " - " + fmtDate(dueMin) + " (in " + fmtDuration(dueMin - simNow()) + ")";
  else                text = String(taskMid[t]) + " in " + fmtDuration(dueMin - simNow());
  if (text != lastNextText) {
    lastNextText = text;
    Blynk.virtualWrite(V13, text);
  }

  // Care schedule label: shows ONE task at a time and rotates every 4 s
  // (a Blynk label cannot scroll, so the text changes instead)
  if (timeReady && millis() - lastRotMs >= 4000UL) {
    lastRotMs = millis();
    rotIdx = (rotIdx + 1) % NUM_TASKS;
    Blynk.virtualWrite(V15, String(rotIdx + 1) + "/5  " + taskMid[rotIdx] + ": " +
                            fmtDate(lastDoneMin[rotIdx] + taskEveryMin[rotIdx]));
  }

  // LCD first line
  String l0 = lcdNextText();
  if (l0 != lastLcd0) {
    lastLcd0 = l0;
    printLcd0(l0);
  }
}

// ---------- Blynk ----------
BLYNK_CONNECTED() {
  if (!nowPlayingSet) Blynk.virtualWrite(V4, "Press Start Care");   // clears an old song left from a previous run
  Blynk.syncVirtual(V14);
  Blynk.virtualWrite(V11, alertLevel);
  Blynk.virtualWrite(V16, alertActive ? lastAlert : String("All good - fish are happy"));
  lastNextText = "";      // resend the next-task label
  lastSendMs = 0;         // resend all sensor values
}

BLYNK_WRITE(V1) {         // Start Care: the SYSTEM picks the task
  if (param.asInt() == 1 && !taskRunning) startRequested = true;
}

BLYNK_WRITE(V14) {        // Auto mode switch
  autoMode = (param.asInt() == 1);
  if (!taskRunning) showIdle();
}

// ---------- Arduino ----------
void setup() {
  Serial.begin(115200);

  pinMode(BTN_PIN, INPUT_PULLUP);
  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  pinMode(RELAY_PIN, OUTPUT);
  pinMode(HEATER_PIN, OUTPUT);
  pinMode(FAN_PIN, OUTPUT);
  setPump(false);
  digitalWrite(HEATER_PIN, LOW);
  digitalWrite(FAN_PIN, LOW);

  feeder.attach(SERVO_PIN);
  feeder.write(0);

  sensors.begin();

  ring.begin();
  ring.setBrightness(120);
  setRing(255, 218, 193);

  lcd.init();
  lcd.backlight();
  lcdLine(0, "AquaPulse <3");
  lcdLine(1, "Connecting...");

  randomSeed(esp_random());

  secureClient.setInsecure();                   // for the Wokwi test only
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setCallback(onMqtt);
  mqtt.setBufferSize(512);
  mqtt.setKeepAlive(30);

  // Press "Start Simulation" -> Wi-Fi -> Blynk AND the web dashboard (MQTT) connect together
  Serial.print("WiFi... ");
  lcdLine(1, "WiFi...");
  WiFi.begin(ssid, pass, 6);                    // channel 6 makes Wokwi-GUEST connect faster
  unsigned long t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000UL) delay(250);
  Serial.println(WiFi.status() == WL_CONNECTED ? "connected" : "failed");
  configTime(GMT_OFFSET_SEC, 0, "pool.ntp.org", "time.nist.gov");
  t0 = millis();                                // TLS needs the correct time, so wait for it
  while (time(nullptr) < 1700000000UL && millis() - t0 < 8000UL) delay(200);
  Serial.println(time(nullptr) > 1700000000UL ? "Time synced" : "Time NOT synced");

  lcdLine(1, "Cloud...");
  mqttConnect();                                // EMQX Cloud (TLS) for index.html
  Blynk.config(BLYNK_AUTH_TOKEN);               // Blynk Cloud
  Serial.print("Blynk... ");
  Serial.println(Blynk.connect(8000) ? "connected" : "failed (check token / template name)");
  lastBlynkTry = millis();

  timer.setInterval(2000L, sendSensors);
  timer.setInterval(1000L, schedulerTick);
  timer.setInterval(3000L, publishStatus);
  showIdle();
}

// ---------- Care music session ----------
// Start Care starts it. Every step plays a NEW song for a DIFFERENT care task (the 5 tasks take turns),
// the buzzer sounds, then Blynk and the web dashboard follow. It only stops when the admin presses Pause.
void sessionStep() {
  int t = sessionNext;
  sessionNext = (t + 1) % NUM_TASKS;
  runTask(t);
}

void showNowPlaying() {
  if (curTaskIdx >= 0 && curSongId >= 0)
    Blynk.virtualWrite(V4, String(taskMid[curTaskIdx]) + " ~ " + songFull[curSongId]);
}

void startCare() {                              // Start Care button (Blynk or the real button)
  if (taskRunning) return;
  if (!mqtt.connected()) mqttConnect();         // make sure the web dashboard is connected too
  if (sessionOn) { sessionStep(); return; }     // pressed again = next task and song right now
  bool due = false;
  int t = pickTask(due);
  sessionOn = true;
  autoAdvance = true;
  sessionNext = (t + 1) % NUM_TASKS;
  runTask(t);
}

void handleMusicCmd(int c) {
  if (c == 1) {                                 // Pause by the admin: the session ends
    sessionOn = false;
    Blynk.virtualWrite(V4, "Paused - press Start Care");
    publishStatus();
  } else if (c == 2) {                          // Resume
    sessionOn = true;
    lastStepMs = millis();
    showNowPlaying();
    publishStatus();
  } else if (c == 3) {                          // Next song = next care task
    if (taskRunning || millis() - lastStepMs < 2500UL) return;
    sessionOn = true;
    sessionStep();
  } else if (c == 4) {
    autoAdvance = true;
    lastStepMs = millis();
    publishStatus();
  } else if (c == 5) {
    autoAdvance = false;
    publishStatus();
  }
}

void loop() {
  blynkTick();
  timer.run();
  mqttKeepAlive();

  if (mqttFeedReq) {                          // "Feed now" from the web dashboard
    mqttFeedReq = false;
    runTask(0);
  }
  if (musicCmd) {                             // Pause / Resume / Next / Shuffle from the web dashboard
    int c = musicCmd;
    musicCmd = 0;
    handleMusicCmd(c);
  }
  if (sessionOn && autoAdvance && !taskRunning && millis() - lastStepMs >= STEP_MS) sessionStep();   // backup timer
  if (alarmTestReq) {                         // "Test alarm" from the web dashboard
    alarmTestReq = false;
    playAlarm();
  }
  if (startRequested) {                       // Start Care from Blynk
    startRequested = false;
    startCare();
  }

  if (digitalRead(BTN_PIN) == LOW) {          // physical Start Care button
    delay(30);
    if (digitalRead(BTN_PIN) == LOW) {
      startCare();
      while (digitalRead(BTN_PIN) == LOW) delay(10);
    }
  }
}