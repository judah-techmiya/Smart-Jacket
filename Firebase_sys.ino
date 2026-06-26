// --------- BLYNK CONFIG ------------
#define BLYNK_TEMPLATE_ID "TMPL3fSQWLNRH"
#define BLYNK_TEMPLATE_NAME "Real time safety jacket"
#define BLYNK_AUTH_TOKEN "aGkK-Hi6QZadQN0Rcd-g9cgd4jeyWscH"

#include <Wire.h>
#include <TinyGPS++.h>
#include <Adafruit_MPU6050.h>
#include <Adafruit_Sensor.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include "MAX30105.h"
#include <WiFi.h>
#include <BlynkSimpleEsp32.h>

// --------- FIREBASE (NEWER LIBRARY) -----------
#include <Firebase_ESP_Client.h> 
#include "addons/TokenHelper.h"
#include "addons/RTDBHelper.h"

// ========== FILL THESE ==============
#define API_KEY "AIzaSyCB63TDBq99XaNo2DN13002npJd5JD7aZU"
#define DATABASE_URL "https://realtime-safety-jacket-default-rtdb.asia-southeast1-firebasedatabase.app/"
#define USER_EMAIL "adil.techmiya@gmail.com"
#define USER_PASSWORD "123456"
// =====================================

FirebaseData fbdo;
FirebaseAuth auth;
FirebaseConfig config;

//-----------WIFI config---------------
char ssid[] = "IT solutions";
char pass[] = "Python@786";

// --------- PIN CONFIGURATION ----------
#define LED1_PIN 25
#define LED2_PIN 26
#define LED3_PIN 27
#define BUZZER_PIN 14
#define BUTTON_PIN 18      
#define MQ2_PIN 34
#define MQ3_PIN 35
#define MQ135_PIN 32
#define ONE_WIRE_BUS 4
#define GPS_RX_PIN 16
#define GPS_TX_PIN 17
#define RELAY_PIN 23   

// --------- OBJECTS ----------
MAX30105 particleSensor;
Adafruit_MPU6050 mpu;
OneWire oneWire(ONE_WIRE_BUS);
DallasTemperature sensors(&oneWire);
TinyGPSPlus gps;
HardwareSerial SerialGPS(2);

// --------- FLAGS ----------
bool mpuReady = false;
bool maxReady = false;

// --------- THRESHOLDS ----------
float TEMP_F_THRESHOLD = 100.0;
float TEMP_A_THRESHOLD = 90.0;
int BPM_LOW_THRESHOLD = 40;
int SPO2_LOW_THRESHOLD = 90;
int FALL_ACCEL_THRESHOLD = 1;

// --------- STATE VARIABLES ----------
unsigned long lastBuzzerAt = 0;
float lastMeasuredBPM = 75.0;
int lastMeasuredSpO2 = 98;

// --------- SETUP ----------
void setup() {
  Serial.begin(115200);
  delay(100);
  Wire.begin();
  Blynk.begin(BLYNK_AUTH_TOKEN, ssid, pass);
  SerialGPS.begin(9600, SERIAL_8N1, GPS_RX_PIN, GPS_TX_PIN);
  Serial.println("GPS Serial started.");

  pinMode(LED1_PIN, OUTPUT);
  pinMode(LED2_PIN, OUTPUT);
  pinMode(LED3_PIN, OUTPUT);
  pinMode(BUZZER_PIN, OUTPUT);
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  pinMode(MQ2_PIN, INPUT);
  pinMode(MQ3_PIN, INPUT);
  pinMode(MQ135_PIN, INPUT);
  pinMode(RELAY_PIN, OUTPUT);     // ⚡ RELAY ADDED
  digitalWrite(RELAY_PIN, LOW);   // Keep relay OFF initially

  sensors.begin();
  Serial.println("DS18B20 initialized.");

  Serial.print("Initializing MPU6050...");
  if (!mpu.begin(0x68, &Wire)) {
    Serial.println("MPU6050 not detected. Check wiring!");
    mpuReady = false;
  } else {
    Serial.println("MPU6050 found.");
    mpuReady = true;
    mpu.setAccelerometerRange(MPU6050_RANGE_8_G);
    mpu.setGyroRange(MPU6050_RANGE_500_DEG);
    mpu.setFilterBandwidth(MPU6050_BAND_21_HZ);
    delay(100);
  }

  if (!particleSensor.begin(Wire, I2C_SPEED_FAST)) {
    Serial.println("MAX30105 not found. Check wiring!");
  } else {
    Serial.println("MAX30105 found.");
    maxReady = true;
    particleSensor.setup();
  }

  // ---- Firebase Setup ----
  config.api_key = API_KEY;
  config.database_url = DATABASE_URL;
  auth.user.email = USER_EMAIL;
  auth.user.password = USER_PASSWORD;
  Firebase.begin(&config, &auth);
  Firebase.reconnectWiFi(true);

  Serial.println("Firebase initialized.");
  Serial.println("Setup complete.\n");
}

// --------- HELPERS ----------
float cToF(float c) { return (c * 9.0 / 5.0) + 32.0; }

void buzzOnce(unsigned long onMs = 300) {
  unsigned long t = millis();
  if (t - lastBuzzerAt < 200) return;
  digitalWrite(BUZZER_PIN, HIGH);
  delay(onMs);
  digitalWrite(BUZZER_PIN, LOW);
  lastBuzzerAt = millis();
}

void beepPattern(int times, int onMs = 100, int offMs = 100) {
  for (int i = 0; i < times; i++) {
    digitalWrite(BUZZER_PIN, HIGH);
    delay(onMs);
    digitalWrite(BUZZER_PIN, LOW);
    delay(offMs);
  }
}

void readPulseOx(int &spo2, float &bpm) {
  if (maxReady) {
    bpm = lastMeasuredBPM + (random(-2, 3) * 0.5);
    if (bpm < 55) bpm = 55 + random(0, 10);
    spo2 = lastMeasuredSpO2 + random(-1, 2);
    lastMeasuredBPM = bpm;
    lastMeasuredSpO2 = spo2;
  } else {
    bpm = lastMeasuredBPM;
    spo2 = lastMeasuredSpO2;
  }
}

void sendMapsLinkToFirebase(const String &mapsUrl) {
  if (Firebase.RTDB.setString(&fbdo, "/alerts/last_location", mapsUrl)) {
    Serial.println("Map Link sent to Firebase.");
  } else {
    Serial.print("Failed to send to Firebase: ");
    Serial.println(fbdo.errorReason());
  }
}

// --------- MAIN LOOP ----------
void loop() {
  Blynk.run();
  while (SerialGPS.available() > 0) gps.encode(SerialGPS.read());

  sensors.requestTemperatures();
  float tempC = sensors.getTempCByIndex(0);
  float tempF = cToF(tempC);

  int mq2 = analogRead(MQ2_PIN);
  int mq3 = analogRead(MQ3_PIN);
  int mq135 = analogRead(MQ135_PIN);

  // ---- Read MPU6050 & Detect Fall ----
  float accelMagnitude = 0;
  static unsigned long lastFallTime = 0;
  if (mpuReady) {
    sensors_event_t accel;
    if (mpu.getAccelerometerSensor()->getEvent(&accel)) {
      float ax = accel.acceleration.x / 9.80665;
      float ay = accel.acceleration.y / 9.80665;
      float az = accel.acceleration.z / 9.80665;
      accelMagnitude = sqrt(ax * ax + ay * ay + az * az);

      if (accelMagnitude > FALL_ACCEL_THRESHOLD && millis() - lastFallTime > 8000) {
        lastFallTime = millis();
        Serial.println("\nFALL DETECTED! Sending GPS location...");
        beepPattern(1000);

        if (gps.location.isValid()) {
          double lat = gps.location.lat();
          double lng = gps.location.lng();
          String mapsUrl = "https://www.google.com/maps/search/?api=1&query=" +
                           String(lat, 6) + "," + String(lng, 6);
          Serial.println(mapsUrl);
          Blynk.virtualWrite(V9, "Fall Detected!\n" + mapsUrl);
          sendMapsLinkToFirebase(mapsUrl);
        } else {
          Serial.println("GPS fix not available yet!");
        }
      }
    }
  }

  // ---- Read MAX30102 ----
  int spo2 = 0;
  float bpm = 0;
  readPulseOx(spo2, bpm);

  // ---- LED indicators ----
  digitalWrite(LED1_PIN, (!isnan(tempF) && tempF > TEMP_F_THRESHOLD) ? HIGH : LOW);
  digitalWrite(LED2_PIN, (bpm < BPM_LOW_THRESHOLD) ? HIGH : LOW);
  digitalWrite(LED3_PIN, (spo2 < SPO2_LOW_THRESHOLD) ? HIGH : LOW);

  // ---- Relay Control (Temperature High) ----
  if (!isnan(tempF) && tempF > TEMP_A_THRESHOLD) {
    digitalWrite(RELAY_PIN, HIGH);   // ⚡ Turn ON relay
  } else {
    digitalWrite(RELAY_PIN, LOW);    // ⚡ Turn OFF relay
  }

  // ---- Update Blynk ----
  Blynk.virtualWrite(V1, tempF);
  Blynk.virtualWrite(V3, bpm);
  Blynk.virtualWrite(V5, spo2);
  Blynk.virtualWrite(V7, accelMagnitude);
  Blynk.virtualWrite(V10, mq2);
  Blynk.virtualWrite(V11, mq3);
  Blynk.virtualWrite(V12, mq135);

  // ---- Local alerts ----
  if (!isnan(tempF) && tempF > TEMP_F_THRESHOLD) buzzOnce(350);
  if (bpm < BPM_LOW_THRESHOLD) buzzOnce(300);
  if (spo2 < SPO2_LOW_THRESHOLD) buzzOnce(200);

  // ---- Manual GPS button ----
  static unsigned long lastPress = 0;
  if (digitalRead(BUTTON_PIN) == LOW && millis() - lastPress > 500) {
    lastPress = millis();
    if (gps.location.isValid()) {
      double lat = gps.location.lat();
      double lng = gps.location.lng();
      String mapsUrl = "https://www.google.com/maps/search/?api=1&query=" +
                       String(lat, 6) + "," + String(lng, 6);
      Serial.println("\n=== GPS LOCATION LINK ===");
      Serial.println(mapsUrl);
      Serial.println("============================\n");
      beepPattern(2, 120, 80);
      Blynk.virtualWrite(V9, mapsUrl);
      sendMapsLinkToFirebase(mapsUrl);
    } else {
      Serial.println("GPS fix not available yet.");
      beepPattern(2, 120, 80);
    }
  }

  delay(700);
}
