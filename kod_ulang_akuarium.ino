#include "blynk.h"
#include <WiFiManager.h>
#include <WiFi.h>
#include <BlynkSimpleEsp32.h>
#include <esp_wifi.h>
#include "time.h"
#include <HTTPClient.h>
#include "telegram.h"
#include <OneWire.h>
#include <DallasTemperature.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <FS.h>
#include <SD.h>
#include <SPI.h>

// OLED
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, -1);

// DS18B20
#define ONE_WIRE_BUS 26
OneWire oneWire(ONE_WIRE_BUS);
DallasTemperature sensors(&oneWire);
float suhuC = 25.0;

// TDS Sensor Gravity
#define TDS_PIN 34
float tdsValue = 0;

// pH Sensor Gravity
#define PH_SENSOR_PIN 36
float calibration_value = 21.34 + 0.5;
unsigned long int avgval;
int buffer_arr[10], temp;
float ph_act;

// SD card
#define SD_CS_PIN 5

// NTP
const char* ntpServer = "pool.ntp.org";
char timeBuffer[20];
char dateBuffer[20];

void setup() {
  Serial.begin(115200);
  Wire.begin();

  if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    Serial.println("OLED tidak terdeteksi!");
    while (1);
  }
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0, 0);
  display.println("ESP32 Ready!");
  display.display();
  delay(1000);

  WiFiManager wm;
  bool res = wm.autoConnect("Nhunt", "12345678");

  if (!res) {
    Serial.println("Gagal koneksi WiFi!");
    delay(500);
  } else {
    Serial.println("WiFi tersambung...");
    Blynk.config(BLYNK_AUTH_TOKEN);
    Blynk.connect();
  }

  configTime(7 * 3600, 0, ntpServer);
  Serial.println("Sinkronisasi waktu NTP...");
  Blynk.virtualWrite(V11, "Sinkronisasi waktu NTP...");
  delay(1500);

  pinMode(TDS_PIN, INPUT);
  pinMode(PH_SENSOR_PIN, INPUT);

  sensors.begin();

  // inisialisasi SD card
  if (!SD.begin(SD_CS_PIN)) {
    Serial.println("SD Card gagal diinisialisasi!");
    Blynk.virtualWrite(V11, "SD Card gagal!");
  } else {
    Serial.println("SD Card siap.");
    Blynk.virtualWrite(V11, "SD Card siap!");
  }

  WiFi.setSleep(true);
  esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
}

void loop() {
  Blynk.run();

  struct tm timeinfo;
  if (!getLocalTime(&timeinfo)) {
    Serial.println("Gagal mendapatkan waktu NTP!");
    Blynk.virtualWrite(V11, "Gagal mendapatkan waktu NTP!");
    delay(500);
    return;
  }

  strftime(timeBuffer, sizeof(timeBuffer), "%H:%M:%S", &timeinfo);
  strftime(dateBuffer, sizeof(dateBuffer), "%d/%m/%Y", &timeinfo);

  sensors.requestTemperatures();
  float t = sensors.getTempCByIndex(0);
  if (t == DEVICE_DISCONNECTED_C || t < -100 || t > 85) {
    suhuC = 25.0; // fallback
  } else {
    suhuC = t;
  }

  // ---- BACA pH ----
  for (int i = 0; i < 10; i++) {
    buffer_arr[i] = analogRead(PH_SENSOR_PIN);
    delay(20);
  }

  // sort kecil->besar (simple selection sort)
  for (int i = 0; i < 9; i++)
    for (int j = i + 1; j < 10; j++)
      if (buffer_arr[i] > buffer_arr[j]) {
        temp = buffer_arr[i];
        buffer_arr[i] = buffer_arr[j];
        buffer_arr[j] = temp;
      }

  avgval = 0;
  for (int i = 2; i < 8; i++) avgval += buffer_arr[i];
  float avg_adc = avgval / 6.0;
  float voltPH = avg_adc * 3.3 / 4095.0; // rata-rata ADC ke volt
  ph_act = -5.70 * voltPH + calibration_value;

  // ---- BACA TDS ----
  int adcValue = analogRead(TDS_PIN);
  float volt = adcValue * (3.3 / 4095.0);
  // lebih efisien ketimbang pow()
  float v2 = volt * volt;
  float v3 = v2 * volt;
  float ec = 133.42 * v3 - 255.86 * v2 + 857.39 * volt;
  float ec25 = ec / (1 + 0.02 * (suhuC - 25.0));
  tdsValue = ec25 * 0.5;

  // ---- Hitung Kualitas Air ----
  String kualitas = kualitasAir(tdsValue, ph_act);

  // ---- OLED ----
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);

  display.setTextSize(1);
  display.setCursor(0, 0);   display.print(dateBuffer);
  display.setCursor(80, 0);  display.print(timeBuffer);

  display.setCursor(0, 12);
  display.println("Monitor Water Quality");

  display.setCursor(0, 28);
  display.print("TDS: ");
  display.print(tdsValue, 0);
  display.println(" ppm");

  display.setCursor(75, 28);
  display.print("pH : ");
  display.println(ph_act, 2);

  display.setCursor(0, 40);
  display.print("Suhu: ");
  display.print(suhuC, 1);
  display.print(" C");

  display.setCursor(0, 52);
  display.print("Qual: ");
  display.println(kualitas);

  display.display();

  // ---- Simpan ke SD Card (format CSV sederhana) ----
  {
    File myFile = SD.open("/monitoring_akuariumreal.csv", FILE_APPEND);
    if (myFile) {
      myFile.print(dateBuffer);
      myFile.print(",");
      myFile.print(timeBuffer);
      myFile.print(",");
      myFile.print(suhuC, 2);
      myFile.print(",");
      myFile.print(tdsValue, 2);
      myFile.print(",");
      myFile.print(ph_act, 2);
      myFile.print(",");
      myFile.print(kualitas);
      myFile.println();
      myFile.close();

      Serial.println("Data tersimpan ke SD Card.");
      Blynk.virtualWrite(V11, "Data tersimpan ke SD Card");
    } else {
      Serial.println("Gagal menyimpan data ke SD Card!");
      Blynk.virtualWrite(V11, "Gagal menyimpan data ke SD Card!");
    }
  }

  // ---- Blynk ----
  Blynk.virtualWrite(V10, suhuC);
  Blynk.virtualWrite(V4, tdsValue);
  Blynk.virtualWrite(V3, kualitas);   // <-- kualitas air
  Blynk.virtualWrite(V2, ph_act);
  Blynk.virtualWrite(V8, dateBuffer);
  Blynk.virtualWrite(V9, timeBuffer);

  // ---- Telegram (dengan rate limit) ----
  String pesan = "📡 *Monitoring Air*\n";
  pesan += "📅 " + String(dateBuffer) + "\n";
  pesan += "⏰ " + String(timeBuffer) + "\n";
  pesan += "🌡 Suhu: " + String(suhuC, 2) + " °C\n";
  pesan += "💧 TDS: " + String(tdsValue, 2) + " ppm\n";
  pesan += "📊 Kualitas: " + kualitas + "\n";
  pesan += "🧪 pH : " + String(ph_act, 2) + "\n";
  pesan += "Masuk mode sleep ringan 10menit.\n";
  pesan += "⚙ Sistem berjalan normal.\n";

  kirimPesanTelegram(pesan);

  Blynk.virtualWrite(V11, "kirim Pesan Ke Telegram");

  Serial.println("Masuk mode sleep ringan 10menit");
  Blynk.virtualWrite(V11, "Masuk mode sleep ringan 10menit");
  // Pastikan semua data sudah terkirim dulu
  WiFi.setSleep(true);
  unsigned long start = millis();
  while (millis() - start < 600000) {
    Blynk.run();
    delay(100);
  }

  Serial.println("Bangun dari sleep ringan!");
  Blynk.virtualWrite(V11, "Bangun dari sleep ringan!");
}

// FUNGSI KUALITAS AIR (TDS + pH)
String kualitasAir(float tds, float ph) {
  if (tds < 50 || ph < 6.0) return "Kurang Baik";
  else if (tds < 150 && ph >= 6.0 && ph < 7.5) return "Sangat Baik";
  else if (tds < 250 && ph >= 6.0 && ph < 8.0) return "Baik";
  else if (tds < 300 && ph >= 5.5 && ph < 8.5) return "Buruk";
  else return "Sangat Buruk";
}

// ---- Telegram ----
void kirimPesanTelegram(String pesan) {
  if (WiFi.status() != WL_CONNECTED) return;

  HTTPClient http;
  String url = "https://api.telegram.org/bot" + botToken +
               "/sendMessage?chat_id=" + chatID +
               "&text=" + urlencode(pesan) + "&parse_mode=Markdown";

  http.begin(url);
  int httpCode = http.GET();
  if (httpCode > 0) {
    Serial.printf("Telegram HTTP code: %d\n", httpCode);
  } else {
    Serial.printf("Telegram request failed, error: %s\n", http.errorToString(httpCode).c_str());
  }
  http.end();
}

// ---- URL Encode ----
String urlencode(String str) {
  String encoded = "";
  char hex[4];
  for (int i = 0; i < str.length(); i++) {
    unsigned char c = (unsigned char) str.charAt(i);
    if ( (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ) {
      encoded += (char)c;
    } else {
      sprintf(hex, "%%%02X", c);
      encoded += String(hex);
    }
  }
  return encoded;
}
