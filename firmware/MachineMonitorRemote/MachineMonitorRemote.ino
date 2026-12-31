#include <WiFi.h>
#include <PubSubClient.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <math.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

// ============== WIFI ==============
#define WIFI_SSID     "YOUR_WIFI_SSID"
#define WIFI_PASSWORD "YOUR_WIFI_PASSWORD"

// ============== MQTT ==============
const char* MQTT_BROKER = "broker.emqx.io";
const int MQTT_PORT = 1883;

const char* MQTT_TOPIC =
  "machine_monitor/machine_01/telemetry";

WiFiClient wifiClient;
PubSubClient mqtt(wifiClient);

// ============== OLED DISPLAY ==============
#define SCREEN_WIDTH  128
#define SCREEN_HEIGHT  64
#define OLED_RESET     -1
#define OLED_ADDRESS 0x3C

#define OLED_SDA 21
#define OLED_SCL 22

Adafruit_SSD1306 display(
  SCREEN_WIDTH,
  SCREEN_HEIGHT,
  &Wire,
  OLED_RESET
);

bool oledReady = false;

// ============== GPIO PINS ==============
#define VOLTAGE_PIN   33
#define CURRENT_PIN   35
#define VIBRATION_PIN 32
#define TEMP_PIN       4

#define MOTOR_EN      25
#define MOTOR_IN1     26
#define MOTOR_IN2     14

// ============== MOTOR ==============
// Normally-open local enable switch between GPIO27 and GND.
const int MOTOR_ENABLE_SWITCH = 27;
const unsigned long MOTOR_TIMEOUT_MS = 3000;
const char* MOTOR_COMMAND_TOPIC = "machine_monitor/machine_01/motor/command";
uint8_t motorPwm = 0;
bool motorArmed = false;
unsigned long lastMotorCommand = 0;

// ============== SENSORS ==============

// Voltage sensor, verified 5:1 divider
const float VOLTAGE_RATIO = 5.0f;

// ACS712 sensitivity
// 5A  = 185 mV/A
// 20A = 100 mV/A
// 30A = 66 mV/A
const float ACS_SENSITIVITY = 185.0f;

// ACS712 output through 10k / 15k divider
const float CURRENT_DIVIDER = 0.6f;

// 1.0 for compatible 3.3V output
// 0.6 for 10k / 15k divider
const float VIBRATION_DIVIDER = 1.0f;

float currentZero_mV = 0;
bool currentCalibrated = false;

// ============== TEMPERATURE ==============
OneWire oneWire(TEMP_PIN);
DallasTemperature tempSensor(&oneWire);

// ============== TIMING ==============
const unsigned long UPLOAD_INTERVAL = 5000;
unsigned long lastUpload = 0;
unsigned long lastReconnect = 0;

// ============== OLED READINGS ==============
void showReadings(
  float voltage,
  bool voltageValid,
  float current,
  bool currentValid,
  float power,
  float temperature,
  bool tempValid,
  float vibrationRMS
) {
  if (!oledReady) return;

  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setTextWrap(false);
  display.setCursor(0, 0);

  display.println("MACHINE 01");

  if (voltageValid) {
    display.printf("Voltage: %.2f V\n", voltage);
  } else {
    display.println("Voltage: --");
  }

  if (currentValid) {
    display.printf("Current: %.3f A\n", current);
  } else {
    display.println("Current: --");
  }

  if (voltageValid && currentValid) {
    display.printf("Power: %.2f W\n", power);
  } else {
    display.println("Power: --");
  }

  if (tempValid) {
    display.printf("Temp: %.2f C\n", temperature);
  } else {
    display.println("Temp: error");
  }

  display.printf("Vib RMS: %.2f mV\n", vibrationRMS);

  display.printf(
    "Motor: %s\n",
    motorPwm > 0 ? "ON" : "OFF"
  );

  display.display();
}

// ============== CURRENT CALIBRATION ==============
void calibrateCurrent() {
  float sum = 0;

  for (int i = 0; i < 300; i++) {
    sum += analogReadMilliVolts(CURRENT_PIN);
    delay(2);
  }

  currentZero_mV = sum / 300.0f;

  // Expected approximately 1500 mV with
  // powered ACS712 and 0.6 divider.
  currentCalibrated =
    currentZero_mV >= 1200 &&
    currentZero_mV <= 1800;

  Serial.printf(
    "Current zero: %.2f mV\n",
    currentZero_mV
  );

  if (!currentCalibrated) {
    Serial.println("Check ACS712 power and wiring!");
  }
}

// ============== MOTOR CONTROL ==============
void setMotorPwm(uint8_t pwm) {
  if (pwm == 0) {
    analogWrite(MOTOR_EN, 0);
    digitalWrite(MOTOR_IN1, LOW);
    digitalWrite(MOTOR_IN2, LOW);
  } else {
    digitalWrite(MOTOR_IN1, HIGH);
    digitalWrite(MOTOR_IN2, LOW);
    analogWrite(MOTOR_EN, pwm);
  }
  motorPwm = pwm;
}

void disarmMotor() {
  if (motorPwm != 0) setMotorPwm(0);
  motorArmed = false;
}

void serviceMotor() {
  if (digitalRead(MOTOR_ENABLE_SWITCH) != LOW ||
      WiFi.status() != WL_CONNECTED || !mqtt.connected() ||
      (motorArmed && millis() - lastMotorCommand > MOTOR_TIMEOUT_MS)) {
    disarmMotor();
  }
}

void onMqttMessage(char* topic, byte* payload, unsigned int length) {
  if (strcmp(topic, MOTOR_COMMAND_TOPIC) != 0 || length < 1 || length > 3) return;
  unsigned int value = 0;
  for (unsigned int i = 0; i < length; i++) {
    if (payload[i] < '0' || payload[i] > '9') return;
    value = value * 10 + (payload[i] - '0');
  }
  if (value > 255 || digitalRead(MOTOR_ENABLE_SWITCH) != LOW) return;
  // A zero command must arrive after any disarm before nonzero commands work.
  if (value == 0) {
    setMotorPwm(0);
    motorArmed = true;
    lastMotorCommand = millis();
  } else if (motorArmed && millis() - lastMotorCommand <= MOTOR_TIMEOUT_MS) {
    lastMotorCommand = millis();
    setMotorPwm((uint8_t)value);
  } else {
    disarmMotor();
  }
}

// ============== MQTT CONNECTION ==============
void connectMQTT() {
  if (WiFi.status() != WL_CONNECTED) return;
  if (mqtt.connected()) return;

  if (millis() - lastReconnect < 5000) return;
  lastReconnect = millis();

  char clientId[40];

  uint64_t chipId = ESP.getEfuseMac();

  snprintf(
    clientId,
    sizeof(clientId),
    "machine_%04X%08X",
    (unsigned int)(chipId >> 32),
    (unsigned int)chipId
  );

  Serial.print("Connecting to MQTT... ");

  if (mqtt.connect(clientId)) {
    Serial.println("Connected!");
    if (!mqtt.subscribe(MOTOR_COMMAND_TOPIC)) {
      Serial.println("Motor command subscription failed");
      mqtt.disconnect();
    }
  } else {
    Serial.printf(
      "Failed, state=%d\n",
      mqtt.state()
    );
  }
}

// ============== FORMAT READING ==============
void formatReading(
  char* out,
  size_t size,
  float value,
  bool valid
) {
  if (valid && isfinite(value)) {
    snprintf(out, size, "%.3f", value);
  } else {
    snprintf(out, size, "null");
  }
}

// ============== READ AND PUBLISH ==============
void readAndPublish() {
  const int samples = 250;

  float voltageSum = 0;
  float currentSum = 0;
  float vibrationMean = 0;
  float vibrationM2 = 0;

  // Sample analog sensors
  for (int i = 0; i < samples; i++) {
    voltageSum += analogReadMilliVolts(VOLTAGE_PIN);

    currentSum += analogReadMilliVolts(CURRENT_PIN);

    float vib =
      analogReadMilliVolts(VIBRATION_PIN)
      / VIBRATION_DIVIDER;

    float delta = vib - vibrationMean;

    vibrationMean += delta / (i + 1);

    vibrationM2 +=
      delta * (vib - vibrationMean);

    serviceMotor();
    delay(2);
  }

  // Calculate voltage
  float voltageADC = voltageSum / samples;

  float voltage =
    voltageADC / 1000.0f * VOLTAGE_RATIO;

  // Calculate current
  float currentADC = currentSum / samples;

  float current =
    (currentADC - currentZero_mV)
    / (ACS_SENSITIVITY * CURRENT_DIVIDER);

  // Calculate power
  float power = voltage * current;

  // Calculate vibration RMS
  float vibrationRMS =
    sqrtf(fmaxf(0, vibrationM2 / samples));

  // Read DS18B20 temperature
  float temperature =
    tempSensor.getTempCByIndex(0);
  tempSensor.requestTemperatures();

  bool tempValid =
    temperature >= -55 && temperature <= 125;

  bool voltageValid = voltageADC > 160;

  bool currentValid = currentCalibrated;

  // ============== OLED UPDATE ==============
  showReadings(
    voltage,
    voltageValid,
    current,
    currentValid,
    power,
    temperature,
    tempValid,
    vibrationRMS
  );

  // ============== SERIAL MONITOR ==============
  Serial.println();
  Serial.println("----- MACHINE STATUS -----");

  Serial.printf(
    "Voltage ADC: %.2f mV\n",
    voltageADC
  );

  Serial.printf(
    "Voltage: %.2f V\n",
    voltage
  );

  Serial.printf(
    "Current ADC: %.2f mV\n",
    currentADC
  );

  Serial.printf(
    "Current: %.3f A\n",
    current
  );

  Serial.printf(
    "Power: %.2f W\n",
    power
  );

  if (tempValid) {
    Serial.printf(
      "Temperature: %.2f C\n",
      temperature
    );
  } else {
    Serial.println("Temperature sensor error");
  }

  Serial.printf(
    "Vibration RMS: %.2f mV\n",
    vibrationRMS
  );

  Serial.printf(
    "Motor: %s\n",
    motorPwm > 0 ? "ON" : "OFF"
  );

  // ============== PREPARE JSON ==============
  char voltageStr[24];
  char currentStr[24];
  char powerStr[24];
  char tempStr[24];
  char payload[512];

  formatReading(
    voltageStr,
    sizeof(voltageStr),
    voltage,
    voltageValid
  );

  formatReading(
    currentStr,
    sizeof(currentStr),
    current,
    currentValid
  );

  formatReading(
    powerStr,
    sizeof(powerStr),
    power,
    voltageValid && currentValid
  );

  formatReading(
    tempStr,
    sizeof(tempStr),
    temperature,
    tempValid
  );

  snprintf(
    payload,
    sizeof(payload),
    "{"
      "\"machine_id\":\"machine_01\","
      "\"voltage_V\":%s,"
      "\"current_A\":%s,"
      "\"power_W\":%s,"
      "\"temperature_C\":%s,"
      "\"vibration_rms_mV\":%.2f,"
      "\"motor_command_on\":%s,"
      "\"motor_pwm\":%d"
    "}",
    voltageStr,
    currentStr,
    powerStr,
    tempStr,
    vibrationRMS,
    motorPwm > 0 ? "true" : "false",
    motorPwm
  );

  // ============== MQTT PUBLISH ==============
  if (mqtt.connected()) {
    if (mqtt.publish(MQTT_TOPIC, payload)) {
      Serial.println("MQTT publish successful");
      Serial.println(payload);
    } else {
      Serial.println("MQTT publish failed");
    }
  } else {
    Serial.println("MQTT disconnected");
  }
}

// ============== SETUP ==============
void setup() {
  Serial.begin(115200);
  delay(1000);

  // ============== OLED INITIALIZATION ==============
  Wire.begin(OLED_SDA, OLED_SCL);

  oledReady = display.begin(
    SSD1306_SWITCHCAPVCC,
    OLED_ADDRESS
  );

  if (oledReady) {
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(0, 0);

    display.println("MACHINE MONITOR");
    display.println();
    display.println("Starting...");

    display.display();

    Serial.println("OLED initialized");
  } else {
    Serial.println("OLED initialization failed");
  }

  // ============== MOTOR INITIALIZATION ==============
  pinMode(MOTOR_ENABLE_SWITCH, INPUT_PULLUP);
  pinMode(MOTOR_EN, OUTPUT);
  pinMode(MOTOR_IN1, OUTPUT);
  pinMode(MOTOR_IN2, OUTPUT);

  digitalWrite(MOTOR_EN, LOW);
  digitalWrite(MOTOR_IN1, LOW);
  digitalWrite(MOTOR_IN2, LOW);

  // ============== ADC INITIALIZATION ==============
  analogReadResolution(12);

  analogSetPinAttenuation(
    VOLTAGE_PIN,
    ADC_11db
  );

  analogSetPinAttenuation(
    CURRENT_PIN,
    ADC_11db
  );

  analogSetPinAttenuation(
    VIBRATION_PIN,
    ADC_11db
  );

  // ============== TEMPERATURE ==============
  tempSensor.begin();
  // Start conversions asynchronously so motor checks are not blocked.
  tempSensor.setWaitForConversion(false);
  tempSensor.requestTemperatures();

  Serial.print("DS18B20 sensors found: ");
  Serial.println(tempSensor.getDeviceCount());

  // ============== CURRENT CALIBRATION ==============
  // No current should flow through ACS712
  // during calibration.

  Serial.println("Calibrating ACS712...");

  if (oledReady) {
    display.clearDisplay();
    display.setCursor(0, 0);
    display.println("Calibrating ACS712");
    display.println("Keep current at zero");
    display.display();
  }

  delay(1000);
  calibrateCurrent();

  // ============== WIFI ==============
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  Serial.print("Connecting to Wi-Fi");

  if (oledReady) {
    display.clearDisplay();
    display.setCursor(0, 0);
    display.println("Connecting Wi-Fi...");
    display.display();
  }

  unsigned long start = millis();

  while (
    WiFi.status() != WL_CONNECTED &&
    millis() - start < 20000
  ) {
    delay(500);
    Serial.print(".");
  }

  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("Wi-Fi connected");
    Serial.println(WiFi.localIP());

    if (oledReady) {
      display.clearDisplay();
      display.setCursor(0, 0);
      display.println("Wi-Fi connected");
      display.print("IP: ");
      display.println(WiFi.localIP());
      display.display();
    }
  } else {
    Serial.println("Wi-Fi connection pending");

    if (oledReady) {
      display.clearDisplay();
      display.setCursor(0, 0);
      display.println("Wi-Fi pending");
      display.println("Local monitoring");
      display.display();
    }
  }

  // ============== MQTT ==============
  mqtt.setServer(
    MQTT_BROKER,
    MQTT_PORT
  );

  mqtt.setBufferSize(512);
  mqtt.setCallback(onMqttMessage);

  // ============== MOTOR ==============
  setMotorPwm(0);

  Serial.println("Machine monitoring started");

  // Read immediately after setup
  readAndPublish();
  lastUpload = millis();
}

// ============== LOOP ==============
void loop() {
  serviceMotor();
  if (WiFi.status() == WL_CONNECTED) {
    connectMQTT();
    mqtt.loop();
  }
  serviceMotor();

  // Update sensor readings and OLED every 5 seconds.
  // Local readings continue when Wi-Fi is disconnected.
  if (millis() - lastUpload >= UPLOAD_INTERVAL) {
    lastUpload = millis();
    readAndPublish();
  }

  delay(10);
}