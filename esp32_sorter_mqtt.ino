#include <WiFi.h>
#include <PubSubClient.h>

// --- Wi-Fi & MQTT Settings ---
const char* WIFI_SSID     = "Your wifi ssid";
const char* WIFI_PASSWORD = "your wifi password";
const char* MQTT_BROKER   = "broker.hivemq.com";
const int   MQTT_PORT     = 1883;
const char* TOPIC_STATUS  = "sorter/status";
const char* TOPIC_CMD     = "sorter/cmd";

// --- Single L298N Motor Driver Pins ---
// Pair 1 (OUT1 & OUT2): Conveyor 1 (feed & drop)
const int ENA = 13; // Speed (PWM)
const int IN1 = 27; // Direction A
const int IN2 = 26; // Direction B

// Pair 2 (OUT3 & OUT4): Conveyor 2 (3-box aligner)
const int IN3 = 25; // Direction A
const int IN4 = 33; // Direction B
const int ENB = 32; // Speed (PWM)

// --- PWM Speed Settings (0..255; lower = slower, higher = faster) ---
const int PWM_FREQ        = 1000;
const int PWM_RESOLUTION  = 8;    // 8-bit resolution -> 0 to 255
const int CONV1_SPEED_PWM = 120;  // Tune speed for Conveyor 1 (120..255)
const int CONV2_SPEED_PWM = 120;  // Tune speed for Conveyor 2 (120..255)

// --- HC-SR04 Ultrasonic Pins ---
const int TRIG_PIN = 5;
const int ECHO_PIN = 35; // Input-only pin with 1k / 2k voltage divider

// --- TCS3200 Color Sensor Pins ---
const int S0 = 19;
const int S1 = 18;
const int S2 = 17;
const int S3 = 16;
const int COLOR_OUT = 4;

// --- Calibration Constants (Updated with your measurements) ---
const float BASELINE_EMPTY_CM    = 9.5;  // Distance from HC-SR04 to empty belt/surface
const float MIN_OBJECT_HEIGHT_CM = 0.8;  // Ignore tiny surface noise below threshold
const float BIG_CUBE_MIN_CM      = 3.05; // Midpoint between 2.1 cm (small) and 4.0 cm (tall)

// Physical travel distances on Conveyor 1 (cm)
const float DIST_COLOR_TO_ULTRASONIC_CM = 2.0;
const float DIST_ULTRASONIC_TO_DROP_CM  = 25.0;

// Conveyor 1 speed in cm/sec (tune this to match CONV1_SPEED_PWM and belt linear speed)
const float CONV1_SPEED_CM_PER_SEC = 10.0;

// Conveyor 2 step duration per box slot (1..3)
const unsigned long CONV2_STEP_MS = 450;
const unsigned long COOLDOWN_MS   = 1500;

enum DetectedColor {
  COL_NONE,
  COL_RED,
  COL_YELLOW,
  COL_OTHER
};

enum CubeClass {
  CUBE_NONE,
  RED_BIG,
  RED_SMALL,
  YELLOW_BIG,
  YELLOW_SMALL
};

WiFiClient espClient;
PubSubClient mqttClient(espClient);

bool autoMode = true;
int currentBoxSlot = 1; // Tracks current box index (1..3) on Conveyor 2
unsigned long lastSortTime = 0;

String lastState = "IDLE";
String lastCubeLabel = "NONE";
float lastHeightCm = 0.0;
int lastTargetBox = 0;

void setPwmSpeed(int pin, int duty) {
  int clamped = constrain(duty, 0, 255);
  ledcWrite(pin, clamped);
}

unsigned long distanceCmToMs(float distCm, float speedCmPerSec) {
  if (distCm <= 0.0f || speedCmPerSec <= 0.0f) return 0;
  float seconds = distCm / speedCmPerSec;
  return (unsigned long)(seconds * 1000.0f);
}

void publishStatus(const String& eventNote = "") {
  if (!mqttClient.connected()) return;

  String payload = "{";
  payload += "\"state\":\"" + lastState + "\",";
  payload += "\"auto\":" + String(autoMode ? "true" : "false") + ",";
  payload += "\"cube\":\"" + lastCubeLabel + "\",";
  payload += "\"height_cm\":" + String(lastHeightCm, 1) + ",";
  payload += "\"target_box\":" + String(lastTargetBox) + ",";
  payload += "\"current_box\":" + String(currentBoxSlot) + ",";
  payload += "\"note\":\"" + eventNote + "\"";
  payload += "}";

  mqttClient.publish(TOPIC_STATUS, payload.c_str(), true);
}

void stopConv1() {
  setPwmSpeed(ENA, 0);
  digitalWrite(IN1, LOW);
  digitalWrite(IN2, LOW);
}

void stopConv2() {
  setPwmSpeed(ENB, 0);
  digitalWrite(IN3, LOW);
  digitalWrite(IN4, LOW);
}

void stopAllMotors() {
  stopConv1();
  stopConv2();
}

void runConv1(bool forward, unsigned long durationMs, int speedPwm = CONV1_SPEED_PWM) {
  stopConv2();
  digitalWrite(IN2, forward ? HIGH : LOW);
  digitalWrite(IN1, forward ? LOW : HIGH);
  setPwmSpeed(ENA, speedPwm);
  delay(durationMs);
  stopConv1();
}

void runConv2(bool forward, unsigned long durationMs, int speedPwm = CONV2_SPEED_PWM) {
  stopConv1();
  digitalWrite(IN3, forward ? HIGH : LOW);
  digitalWrite(IN4, forward ? LOW : HIGH);
  setPwmSpeed(ENB, speedPwm);
  delay(durationMs);
  stopConv2();
}

float readUltrasonicCm() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(3);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);

  long duration = pulseIn(ECHO_PIN, HIGH, 30000);
  if (duration == 0) return -1.0;
  return (duration * 0.0343f) / 2.0f;
}

unsigned long readColorChannel(bool s2State, bool s3State) {
  digitalWrite(S2, s2State ? HIGH : LOW);
  digitalWrite(S3, s3State ? HIGH : LOW);
  delay(25);
  return pulseIn(COLOR_OUT, LOW, 50000);
}

void readColorValues(unsigned long &r, unsigned long &g, unsigned long &b) {
  r = readColorChannel(LOW, LOW);   // Red filter
  g = readColorChannel(HIGH, HIGH); // Green filter
  b = readColorChannel(LOW, HIGH);  // Blue filter
}

// Calibrated for RED vs YELLOW (lower pulse width = stronger reflected light)
DetectedColor classifyRedOrYellow(unsigned long r, unsigned long g, unsigned long b) {
  if (r == 0 || g == 0 || b == 0) return COL_OTHER;

  // Yellow sample range: R ~ 73..76, G ~ 102..105, B ~ 101..104
  bool yellowRange = (r >= 60 && r <= 95) &&
                     (g >= 85 && g <= 125) &&
                     (b >= 85 && b <= 125) &&
                     (abs((long)g - (long)b) <= 15) &&
                     (g > r + 15) && (b > r + 15);

  if (yellowRange) {
    return COL_YELLOW;
  }

  if (r < g && r < b && (g - r) >= 30) {
    return COL_RED;
  }

  return COL_OTHER;
}

// 3 boxes: Box 1 = RED_BIG, Box 2 = RED_SMALL, Box 3 = YELLOW_BIG
int boxForCube(CubeClass c) {
  switch (c) {
    case RED_BIG:    return 1;
    case RED_SMALL:  return 2;
    case YELLOW_BIG: return 3;
    default:         return 0; // Unassigned on 3-box setup (e.g., YELLOW_SMALL)
  }
}

String cubeName(CubeClass c) {
  switch (c) {
    case RED_BIG:      return "RED_BIG";
    case RED_SMALL:    return "RED_SMALL";
    case YELLOW_BIG:   return "YELLOW_BIG";
    case YELLOW_SMALL: return "YELLOW_SMALL";
    default:           return "UNKNOWN";
  }
}

void alignConveyor2ToBox(int targetBox) {
  if (targetBox < 1 || targetBox > 3) return;

  lastState = "ALIGNING_BOX";
  lastTargetBox = targetBox;
  publishStatus("Aligning Conveyor 2 to Box " + String(targetBox));

  int delta = targetBox - currentBoxSlot;
  if (delta > 0) {
    runConv2(true, (unsigned long)delta * CONV2_STEP_MS, CONV2_SPEED_PWM);
  } else if (delta < 0) {
    runConv2(false, (unsigned long)(-delta) * CONV2_STEP_MS, CONV2_SPEED_PWM);
  }

  currentBoxSlot = targetBox;
  publishStatus("Box " + String(currentBoxSlot) + " aligned");
}

void executeSortSequence() {
  unsigned long r, g, b;
  readColorValues(r, g, b);
  DetectedColor col = classifyRedOrYellow(r, g, b);

  if (col != COL_RED && col != COL_YELLOW) {
    Serial.println("[SORT] Color not Red or Yellow -> skipping.");
    return;
  }

  lastState = "COLOR_CAPTURED";
  lastCubeLabel = (col == COL_RED) ? "RED_PENDING" : "YELLOW_PENDING";
  publishStatus("Color captured; moving to ultrasonic sensor");

  // 1. Move from color sensor to ultrasonic sensor, then stop Conveyor 1
  unsigned long toHeightMs = distanceCmToMs(DIST_COLOR_TO_ULTRASONIC_CM, CONV1_SPEED_CM_PER_SEC);
  runConv1(true, toHeightMs, CONV1_SPEED_PWM);

  // 2. Measure height at ultrasonic sensor
  lastState = "MEASURING_HEIGHT";
  publishStatus("Measuring cube height");

  float distCm = readUltrasonicCm();
  float heightCm = (distCm > 0) ? (BASELINE_EMPTY_CM - distCm) : -1.0;

  if (heightCm < MIN_OBJECT_HEIGHT_CM) {
    Serial.println("[SORT] Height reading invalid or below threshold.");
    lastState = "IDLE";
    publishStatus("Height check failed; Conveyor 1 stopped");
    return;
  }

  bool isBig = (heightCm >= BIG_CUBE_MIN_CM);
  CubeClass classified = CUBE_NONE;
  if (col == COL_RED) {
    classified = isBig ? RED_BIG : RED_SMALL;
  } else {
    classified = isBig ? YELLOW_BIG : YELLOW_SMALL;
  }

  lastHeightCm = heightCm;
  lastCubeLabel = cubeName(classified);
  int targetBox = boxForCube(classified);

  Serial.print("[SORT] Classified: ");
  Serial.print(lastCubeLabel);
  Serial.print(" | Height: ");
  Serial.print(heightCm, 1);
  Serial.print(" cm | Target Box: ");
  Serial.println(targetBox);

  if (targetBox == 0) {
    lastState = "IDLE";
    lastTargetBox = 0;
    lastSortTime = millis();
    publishStatus(lastCubeLabel + " has no assigned box on 3-box conveyor");
    return;
  }

  // 3. Align Conveyor 2 while Conveyor 1 remains stopped
  alignConveyor2ToBox(targetBox);

  // 4. Advance Conveyor 1 to drop the cube into its aligned box
  lastState = "DROPPING_CUBE";
  publishStatus("Advancing to drop " + lastCubeLabel + " into Box " + String(targetBox));
  unsigned long toDropMs = distanceCmToMs(DIST_ULTRASONIC_TO_DROP_CM, CONV1_SPEED_CM_PER_SEC);
  runConv1(true, toDropMs, CONV1_SPEED_PWM);

  lastState = "IDLE";
  lastSortTime = millis();
  publishStatus("Sort complete");
}

void handleCommand(const String& rawCmd) {
  String cmd = rawCmd;
  cmd.trim();
  cmd.toUpperCase();

  Serial.print("[CMD] ");
  Serial.println(cmd);

  if (cmd == "STOP" || cmd == "X") {
    autoMode = false;
    stopAllMotors();
    lastState = "STOPPED";
    publishStatus("Emergency stop engaged");
  } else if (cmd == "AUTO_ON") {
    autoMode = true;
    lastState = "IDLE";
    publishStatus("Auto mode enabled");
  } else if (cmd == "AUTO_OFF") {
    autoMode = false;
    lastState = "MANUAL";
    publishStatus("Auto mode paused");
  } else if (cmd == "CYCLE" || cmd == "S") {
    executeSortSequence();
  } else if (cmd == "CONV1_FWD") {
    runConv1(true, 1000, CONV1_SPEED_PWM);
    publishStatus("Conveyor 1 forward pulse");
  } else if (cmd == "CONV1_REV") {
    runConv1(false, 1000, CONV1_SPEED_PWM);
    publishStatus("Conveyor 1 reverse pulse");
  } else if (cmd == "CONV2_FWD") {
    runConv2(true, CONV2_STEP_MS, CONV2_SPEED_PWM);
    currentBoxSlot = (currentBoxSlot % 3) + 1;
    publishStatus("Conveyor 2 stepped forward -> Box " + String(currentBoxSlot));
  } else if (cmd == "CONV2_REV") {
    runConv2(false, CONV2_STEP_MS, CONV2_SPEED_PWM);
    currentBoxSlot = (currentBoxSlot == 1) ? 3 : (currentBoxSlot - 1);
    publishStatus("Conveyor 2 stepped reverse -> Box " + String(currentBoxSlot));
  }
}

void mqttCallback(char* topic, byte* payload, unsigned int length) {
  String msg;
  for (unsigned int i = 0; i < length; i++) {
    msg += (char)payload[i];
  }
  if (String(topic) == TOPIC_CMD) {
    handleCommand(msg);
  }
}

void connectWiFiAndMqtt() {
  if (WiFi.status() != WL_CONNECTED) {
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    unsigned long startAttempt = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - startAttempt < 10000) {
      delay(250);
    }
  }

  if (WiFi.status() == WL_CONNECTED && !mqttClient.connected()) {
    String clientId = "ESP32_CubeSorter_" + String((uint32_t)ESP.getEfuseMac(), HEX);
    if (mqttClient.connect(clientId.c_str())) {
      mqttClient.subscribe(TOPIC_CMD);
      publishStatus("ESP32 online");
    }
  }
}

void setup() {
  Serial.begin(115200);
  delay(400);

  pinMode(IN1, OUTPUT);
  pinMode(IN2, OUTPUT);
  pinMode(IN3, OUTPUT);
  pinMode(IN4, OUTPUT);

  ledcAttach(ENA, PWM_FREQ, PWM_RESOLUTION);
  ledcAttach(ENB, PWM_FREQ, PWM_RESOLUTION);
  stopAllMotors();

  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  digitalWrite(TRIG_PIN, LOW);

  pinMode(S0, OUTPUT);
  pinMode(S1, OUTPUT);
  pinMode(S2, OUTPUT);
  pinMode(S3, OUTPUT);
  pinMode(COLOR_OUT, INPUT);
  digitalWrite(S0, HIGH);
  digitalWrite(S1, LOW);

  mqttClient.setServer(MQTT_BROKER, MQTT_PORT);
  mqttClient.setCallback(mqttCallback);
  connectWiFiAndMqtt();

  Serial.println("ESP32 3-Box Cube Sorter ready.");
}

void loop() {
  if (!mqttClient.connected()) {
    static unsigned long lastReconnect = 0;
    if (millis() - lastReconnect > 3000) {
      lastReconnect = millis();
      connectWiFiAndMqtt();
    }
  } else {
    mqttClient.loop();
  }

  if (Serial.available() > 0) {
    String line = Serial.readStringUntil('\n');
    handleCommand(line);
  }

  if (autoMode && (millis() - lastSortTime > COOLDOWN_MS)) {
    unsigned long r, g, b;
    readColorValues(r, g, b);
    DetectedColor col = classifyRedOrYellow(r, g, b);
    if (col == COL_RED || col == COL_YELLOW) {
      executeSortSequence();
    }
  }
}
