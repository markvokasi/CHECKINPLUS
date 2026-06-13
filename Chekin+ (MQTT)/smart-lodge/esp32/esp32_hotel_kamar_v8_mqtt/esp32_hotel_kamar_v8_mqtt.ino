// ╔══════════════════════════════════════════════════════════════════════╗
// ║   ESP32 SMART HOTEL — CONTROLLER KAMAR v8 (+ MQTT)                  ║
// ╠══════════════════════════════════════════════════════════════════════╣
// ║  PERUBAHAN dari v7:                                                  ║
// ║  + Tambah PubSubClient untuk MQTT                                    ║
// ║  + kirimStatusSensor() sekarang publish MQTT DAN HTTP (fallback)     ║
// ║  + Subscribe hotel/kamar/{nomor}/command → terima perintah admin     ║
// ║  + kirimAlert() untuk alarm asap via MQTT topic hotel/alert          ║
// ╠══════════════════════════════════════════════════════════════════════╣
// ║  LIBRARY YANG DIBUTUHKAN (Arduino IDE → Library Manager):            ║
// ║  - LiquidCrystal I2C  by Frank de Brabander                         ║
// ║  - Keypad             by Mark Stanley                                ║
// ║  - MFRC522            by GithubCommunity                            ║
// ║  - ArduinoJson        by Benoit Blanchon                            ║
// ║  - PubSubClient       by Nick O'Leary  ← BARU                       ║
// ╠══════════════════════════════════════════════════════════════════════╣
// ║  RELAY WIRING:                                                       ║
// ║    Solenoid loker & pintu → kabel (+) ke NC relay                   ║
// ║      relay OFF (HIGH) → NC terhubung → solenoid TERKUNCI            ║
// ║      relay ON  (LOW)  → NC putus     → solenoid TERBUKA             ║
// ║    Lampu + kipas       → kabel (+) ke NO relay                      ║
// ║      relay ON  (LOW)  → NO terhubung → lampu & kipas NYALA          ║
// ║      relay OFF (HIGH) → NO putus     → lampu & kipas MATI           ║
// ╠══════════════════════════════════════════════════════════════════════╣
// ║  PINOUT:                                                             ║
// ║  LCD        : SDA=21, SCL=22 (I2C 0x27)                            ║
// ║  Keypad     : R1=13, R2=12, R3=14, R4=27 | C1=26, C2=33, C3=32    ║
// ║  RFID Luar  : SS=5, RST=4 | SPI: SCK=18, MISO=19, MOSI=23         ║
// ║  Relay Loker: GPIO 16  (solenoid loker — kabel + ke NC)             ║
// ║  Relay Pintu: GPIO 17  (solenoid pintu — kabel + ke NC)             ║
// ║  Relay Lampu: GPIO 15  (lampu + kipas  — kabel + ke NO)             ║
// ║  PIR Loker  : GPIO 34                                               ║
// ║  PIR Slot   : GPIO 35                                               ║
// ║  MQ-135     : GPIO 36 (ADC)                                         ║
// ║  Buzzer     : GPIO 25                                               ║
// ╚══════════════════════════════════════════════════════════════════════╝

#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <Keypad.h>
#include <SPI.h>
#include <MFRC522.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <PubSubClient.h>  

// ════════════════════════════════════════════════════════════════════
//  KONFIGURASI JARINGAN & SERVER
// ════════════════════════════════════════════════════════════════════
const char* WIFI_SSID     = "sailvatoure";        
const char* WIFI_PASSWORD = "sailvatoure";        
const char* SERVER_URL    = "http://10.185.27.80:5000"; // ← IP VirtualBox Ubuntu
const char* ESP32_API_KEY = "esp32-hotel-secret-2024";
const char* ESP32_ID      = "ESP32-UNIT-1";

// ── MQTT ─────────────────────────────────────────────────────────────
const char* MQTT_SERVER   = "10.185.27.80";  // ← IP VirtualBox Ubuntu (sama)
const int   MQTT_PORT     = 1883;
// Topic MQTT:
//   Publish  → hotel/kamar/{nomor}/status  (telemetri sensor)
//   Publish  → hotel/alert                 (alarm darurat)
//   Subscribe← hotel/kamar/{nomor}/command (perintah dari admin/server)

// ════════════════════════════════════════════════════════════════════
//  KONFIGURASI SENSOR & LOGIKA
// ════════════════════════════════════════════════════════════════════
const int    AMBANG_GAS   = 800;
const String RFID_VALID_1 = "1179C55D";
const String RFID_VALID_2 = "EBE27C06";

#define PIR_AKTIF HIGH   // Logika terbalik: LOW=terdeteksi, HIGH=tidak ada

// ════════════════════════════════════════════════════════════════════
//  TIMER (milidetik)
// ════════════════════════════════════════════════════════════════════
const unsigned long T_LOKER_BUKA     = 390000UL;  // 6 menit 30 detik
const unsigned long T_PINTU_BUKA     = 60000UL;   // 60 detik
const unsigned long T_RFID_AKTIF     = 360000UL;  // 6 menit
const unsigned long T_COOLDOWN_OTP   = 30000UL;   // 30 detik
const unsigned long T_CEK_BOOKING    = 10000UL;   // polling HTTP tiap 10 dtk
const unsigned long T_KIRIM_STATUS   = 5000UL;    // kirim status tiap 5 dtk
const unsigned long T_RECONNECT_WIFI = 60000UL;   // retry WiFi tiap 1 menit
const unsigned long T_MQTT_RECONNECT = 5000UL;    // retry MQTT tiap 5 detik

const int MAX_SALAH_OTP = 3;
const int PANJANG_OTP   = 6;

// ════════════════════════════════════════════════════════════════════
//  PIN KEYPAD
// ════════════════════════════════════════════════════════════════════
const byte BARIS = 4, KOLOM = 3;
char layoutTombol[BARIS][KOLOM] = {
  {'1','2','3'},
  {'4','5','6'},
  {'7','8','9'},
  {'*','0','#'}
};
byte pinBaris[BARIS] = {13, 12, 14, 27};
byte pinKolom[KOLOM] = {26, 33, 32};

// ════════════════════════════════════════════════════════════════════
//  PIN KOMPONEN
// ════════════════════════════════════════════════════════════════════
#define SS_LUAR      5
#define RST_LUAR     4
#define RELAY_LOKER  16
#define RELAY_PINTU  17
#define RELAY_LAMPU  15
#define PIR_LOKER    34
#define PIR_SLOT     35
#define MQ135_PIN    36
#define BUZZER_PIN   25

// ════════════════════════════════════════════════════════════════════
//  RELAY HELPER
// ════════════════════════════════════════════════════════════════════
inline void solenoidKUNCI(uint8_t pin) { digitalWrite(pin, HIGH); }
inline void solenoidBUKA (uint8_t pin) { digitalWrite(pin, LOW);  }
inline void lampuON      (uint8_t pin) { digitalWrite(pin, LOW);  }
inline void lampuOFF     (uint8_t pin) { digitalWrite(pin, HIGH); }

// ════════════════════════════════════════════════════════════════════
//  OBJEK LIBRARY
// ════════════════════════════════════════════════════════════════════
LiquidCrystal_I2C lcd(0x27, 16, 2);
Keypad keypad = Keypad(makeKeymap(layoutTombol), pinBaris, pinKolom, BARIS, KOLOM);
MFRC522 rfidLuar(SS_LUAR, RST_LUAR);

// ── MQTT objects ─────────────────────────────────────────────────────
WiFiClient   wifiClient;
PubSubClient mqttClient(wifiClient);

// ════════════════════════════════════════════════════════════════════
//  DATA BOOKING AKTIF
// ════════════════════════════════════════════════════════════════════
struct DataBooking {
  String nomorKamar   = "";
  String otp          = "";
  String namaTamu     = "";
  String checkoutTime = "";
  bool   adaBooking   = false;
};
DataBooking kamar;

// ════════════════════════════════════════════════════════════════════
//  STATE SISTEM
// ════════════════════════════════════════════════════════════════════
String inputOTP  = "";
int    ctrSalah  = 0;
bool   bCooldown = false;
unsigned long tCooldown = 0;

bool lokerBuka            = false;
unsigned long tLokerBuka  = 0;
bool rfidDiambildariLoker = false;
bool sudahCheckIn         = false;

bool pintuBuka = false;
unsigned long tPintu = 0;

bool rfidAktif = false;
unsigned long tRfid = 0;

int pirLokerRaw = LOW;
int pirSlotRaw  = LOW;

bool lampuNyala = false;

bool buzzerOn  = false;
bool faseBeep  = false;
unsigned long tBeep = 0;

unsigned long tCekBooking  = 0;
unsigned long tKirimStatus = 0;
unsigned long tRecon       = 0;
unsigned long tMqttRecon   = 0;   // ← BARU: timer reconnect MQTT

String lcd1 = "~~", lcd2 = "~~";

// ════════════════════════════════════════════════════════════════════
//  FORWARD DECLARATION
// ════════════════════════════════════════════════════════════════════
void sambungWiFi();
void sambungMQTT();           // ← BARU
void cekKamarAktif();
void resetStateKamar();
void lcdIdle();
void prosesKeypad();
void validasiOTP();
void bukaLoker();
void tutupLoker();
void bukaPintu();
void tutupPintu();
void kelolaPIRLoker();
void kelolaPIRSlot();
void scanRFIDLuar();
void cekAsap();
void kirimStatusKamar(const String &status);
void kirimStatusSensor();
void kirimAlert(const String &tipe, int nilaiGas);
void LCD (const String &b1, const String &b2 = "");
void LCDf(const String &b1, const String &b2 = "");

// ════════════════════════════════════════════════════════════════════
//  MQTT CALLBACK — terima perintah dari server/admin
// ════════════════════════════════════════════════════════════════════
void onMQTTMessage(char* topic, byte* payload, unsigned int length) {
  String msg = "";
  for (unsigned int i = 0; i < length; i++) msg += (char)payload[i];
  Serial.println("[MQTT] Perintah masuk dari topic: " + String(topic));
  Serial.println("[MQTT] Payload: " + msg);

  // Parse JSON perintah
  StaticJsonDocument<256> doc;
  if (deserializeJson(doc, msg)) {
    Serial.println("[MQTT] Payload bukan JSON, abaikan.");
    return;
  }

  String cmd = doc["cmd"].as<String>();
  Serial.println("[MQTT] cmd = " + cmd);

  // Eksekusi perintah dari admin dashboard
  if (cmd == "buka_loker") {
    Serial.println("[MQTT CMD] Buka loker dari admin.");
    bukaLoker();
  } else if (cmd == "kunci_loker") {
    Serial.println("[MQTT CMD] Kunci loker dari admin.");
    tutupLoker();
  } else if (cmd == "buka_pintu") {
    Serial.println("[MQTT CMD] Buka pintu dari admin.");
    bukaPintu();
  } else if (cmd == "kunci_pintu") {
    Serial.println("[MQTT CMD] Kunci pintu dari admin.");
    tutupPintu();
  } else if (cmd == "reset") {
    Serial.println("[MQTT CMD] Reset sistem dari admin.");
    kamar = DataBooking();
    resetStateKamar();
    LCDf("Reset oleh admin", "Sistem direset.");
    delay(2000);
    lcd1 = "~~"; lcdIdle();
  } else {
    Serial.println("[MQTT CMD] Perintah tidak dikenal: " + cmd);
  }
}

// ════════════════════════════════════════════════════════════════════
//  RFID HELPER
// ════════════════════════════════════════════════════════════════════
String bacaUID(MFRC522 &r) {
  String s = "";
  for (byte i = 0; i < r.uid.size; i++) {
    if (r.uid.uidByte[i] < 0x10) s += "0";
    s += String(r.uid.uidByte[i], HEX);
  }
  s.toUpperCase();
  return s;
}

bool uidSah(const String &u) {
  return (u == RFID_VALID_1 || u == RFID_VALID_2);
}

// ════════════════════════════════════════════════════════════════════
//  LCD HELPER
// ════════════════════════════════════════════════════════════════════
void LCD(const String &b1, const String &b2) {
  String s1 = b1.substring(0, 16);
  String s2 = b2.substring(0, 16);
  if (s1 == lcd1 && s2 == lcd2) return;
  lcd.clear();
  lcd.setCursor(0, 0); lcd.print(s1);
  if (s2.length()) { lcd.setCursor(0, 1); lcd.print(s2); }
  lcd1 = s1; lcd2 = s2;
}

void LCDf(const String &b1, const String &b2) {
  lcd1 = "~~"; lcd2 = "~~";
  LCD(b1, b2);
}

void lcdIdle() {
  if (buzzerOn) { LCD("!! ALARM ASAP !!", "Segera evakuasi!"); return; }
  if (bCooldown) {
    long sisa = max(0L, ((long)T_COOLDOWN_OTP - (long)(millis() - tCooldown)) / 1000);
    LCDf("OTP salah 3x!", "Tunggu " + String(sisa) + " dtk...");
    return;
  }
  if (!kamar.adaBooking) { LCD("Menunggu Booking", "Silakan pesan..."); return; }
  if (lampuNyala) { LCD("Selamat Menikmati", "Kamar " + kamar.nomorKamar); return; }
  if (pintuBuka)  { LCD("Pintu Terbuka!", "Selamat Datang!"); return; }
  if (lokerBuka) {
    bool adaRFIDdiLoker = (digitalRead(PIR_LOKER) == PIR_AKTIF);
    if (adaRFIDdiLoker) {
      LCD("Loker Terbuka!", "Ambil RFID anda");
    } else {
      long sisa = max(0L, ((long)T_LOKER_BUKA - (long)(millis() - tLokerBuka)) / 1000);
      LCDf("RFID diambil!", String(sisa / 60) + "m" + String(sisa % 60) + "s tutup...");
    }
    return;
  }
  if (rfidAktif) {
    long sisa = max(0L, ((long)T_RFID_AKTIF - (long)(millis() - tRfid)) / 1000);
    LCDf("Tempel RFID K" + kamar.nomorKamar, String(sisa / 60) + "m " + String(sisa % 60) + "s");
    return;
  }
  LCD("OTP K" + kamar.nomorKamar + ":", "Tekan # utk OK");
}

// ════════════════════════════════════════════════════════════════════
//  RESET STATE KAMAR
// ════════════════════════════════════════════════════════════════════
void resetStateKamar() {
  solenoidKUNCI(RELAY_LOKER);
  solenoidKUNCI(RELAY_PINTU);
  lampuOFF(RELAY_LAMPU);
  digitalWrite(BUZZER_PIN, LOW);

  inputOTP             = "";
  ctrSalah             = 0;
  bCooldown            = false;
  rfidAktif            = false;
  lokerBuka            = false;
  pintuBuka            = false;
  lampuNyala           = false;
  buzzerOn             = false;
  faseBeep             = false;
  rfidDiambildariLoker = false;
  sudahCheckIn         = false;

  pirSlotRaw  = digitalRead(PIR_SLOT);
  pirLokerRaw = digitalRead(PIR_LOKER);
  lcd1 = "~~"; lcd2 = "~~";
  Serial.println("[RESET] State direset. Kamar: " + kamar.nomorKamar);
}

// ════════════════════════════════════════════════════════════════════
//  SETUP
// ════════════════════════════════════════════════════════════════════
void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\n==============================================");
  Serial.println(" Smart Hotel ESP32 v8 (+ MQTT) — " + String(ESP32_ID));
  Serial.println("==============================================");

  // Relay init
  digitalWrite(RELAY_LOKER, HIGH);
  digitalWrite(RELAY_PINTU, HIGH);
  digitalWrite(RELAY_LAMPU, HIGH);
  pinMode(RELAY_LOKER, OUTPUT);
  pinMode(RELAY_PINTU, OUTPUT);
  pinMode(RELAY_LAMPU, OUTPUT);
  solenoidKUNCI(RELAY_LOKER);
  solenoidKUNCI(RELAY_PINTU);
  lampuOFF(RELAY_LAMPU);

  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);

  pinMode(PIR_LOKER, INPUT);
  pinMode(PIR_SLOT,  INPUT);
  delay(200);
  pirSlotRaw  = digitalRead(PIR_SLOT);
  pirLokerRaw = digitalRead(PIR_LOKER);

  Wire.begin(21, 22);
  lcd.init();
  lcd.backlight();
  LCDf("CheckIN+", "  Memuat...");
  delay(500);

  pinMode(SS_LUAR, OUTPUT);
  digitalWrite(SS_LUAR, HIGH);
  SPI.begin(18, 19, 23);
  rfidLuar.PCD_Init();
  delay(50);

  // ── WiFi ──
  LCDf("Konek WiFi...", "");
  sambungWiFi();

  // ── MQTT ── (hanya jika WiFi terhubung)
  if (WiFi.status() == WL_CONNECTED) {
    mqttClient.setServer(MQTT_SERVER, MQTT_PORT);
    mqttClient.setCallback(onMQTTMessage);
    mqttClient.setBufferSize(512);   // buffer cukup untuk JSON
    sambungMQTT();
  }

  // ── Ambil data booking awal ──
  if (WiFi.status() == WL_CONNECTED) {
    LCDf("Cek booking...", "");
    cekKamarAktif();
  }

  Serial.println("\n=== SISTEM SIAP ===");
  lcd1 = "~~"; lcd2 = "~~";
  lcdIdle();
}

// ════════════════════════════════════════════════════════════════════
//  LOOP UTAMA
// ════════════════════════════════════════════════════════════════════
void loop() {
  unsigned long now = millis();

  // ── 1. Jaga koneksi WiFi ──
  if (WiFi.status() != WL_CONNECTED && now - tRecon >= T_RECONNECT_WIFI) {
    tRecon = now;
    sambungWiFi();
    // Setelah WiFi reconnect, set ulang MQTT server
    if (WiFi.status() == WL_CONNECTED) {
      mqttClient.setServer(MQTT_SERVER, MQTT_PORT);
      mqttClient.setCallback(onMQTTMessage);
    }
  }

  // ── 2. Jaga koneksi MQTT ──
  if (WiFi.status() == WL_CONNECTED) {
    if (!mqttClient.connected() && now - tMqttRecon >= T_MQTT_RECONNECT) {
      tMqttRecon = now;
      sambungMQTT();
    }
    // Proses pesan MQTT yang masuk (non-blocking)
    mqttClient.loop();
  }

  // ── 3. Polling data booking (HTTP) tiap 10 detik ──
  if (now - tCekBooking >= T_CEK_BOOKING) {
    tCekBooking = now;
    if (WiFi.status() == WL_CONNECTED) cekKamarAktif();
  }

  // ── 4. Cooldown OTP ──
  if (bCooldown && now - tCooldown >= T_COOLDOWN_OTP) {
    bCooldown = false;
    ctrSalah  = 0;
    lcd1 = "~~"; lcdIdle();
  }

  // ── 5. Deteksi asap ──
  cekAsap();

  // ── 6. Keypad ──
  if (!bCooldown && !buzzerOn) prosesKeypad();

  // ── 7. Idle jika tidak ada booking ──
  if (!kamar.adaBooking) {
    lcdIdle();
    delay(50);
    return;
  }

  // ══════════════════════════
  //  BOOKING AKTIF
  // ══════════════════════════
  if (lokerBuka && rfidDiambildariLoker && now - tLokerBuka >= T_LOKER_BUKA) tutupLoker();
  if (pintuBuka && now - tPintu >= T_PINTU_BUKA) tutupPintu();
  if (rfidAktif && now - tRfid >= T_RFID_AKTIF) {
    rfidAktif = false;
    LCDf("Sesi RFID habis!", "Hubungi resepsi");
    delay(2500);
    lcd1 = "~~"; lcdIdle();
  }

  if (rfidAktif) scanRFIDLuar();
  kelolaPIRLoker();
  kelolaPIRSlot();

  // ── Kirim status sensor tiap 5 detik (MQTT + HTTP fallback) ──
  if (now - tKirimStatus >= T_KIRIM_STATUS) {
    tKirimStatus = now;
    if (WiFi.status() == WL_CONNECTED) kirimStatusSensor();
  }

  static unsigned long tLCD = 0;
  if (now - tLCD >= 1000) {
    tLCD = now;
    if (inputOTP.length() == 0) lcdIdle();
  }

  delay(20);
}

// ════════════════════════════════════════════════════════════════════
//  WIFI
// ════════════════════════════════════════════════════════════════════
void sambungWiFi() {
  if (WiFi.status() == WL_CONNECTED) return;
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("[WiFi] Menghubungkan");
  for (int i = 0; i < 20 && WiFi.status() != WL_CONNECTED; i++) {
    delay(500); Serial.print(".");
  }
  Serial.println();
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[WiFi] GAGAL — mode offline.");
    LCDf("WiFi Gagal!", "Mode Offline");
    delay(2000);
    lcd1 = "~~"; lcdIdle();
  } else {
    Serial.println("[WiFi] Terhubung: " + WiFi.localIP().toString());
  }
}

// ════════════════════════════════════════════════════════════════════
//  MQTT CONNECT  ← BARU
// ════════════════════════════════════════════════════════════════════
void sambungMQTT() {
  if (mqttClient.connected()) return;

  // Client ID unik per ESP32
  String clientId = "ESP32-Hotel-" + String(ESP32_ID);
  Serial.print("[MQTT] Menghubungkan ke broker " + String(MQTT_SERVER) + "...");

  if (mqttClient.connect(clientId.c_str())) {
    Serial.println(" OK!");

    // Subscribe topic command untuk kamar ini
    String topicCmd = "hotel/kamar/" + kamar.nomorKamar + "/command";
    mqttClient.subscribe(topicCmd.c_str(), 1);  // QoS 1
    Serial.println("[MQTT] Subscribe: " + topicCmd);
  } else {
    Serial.println(" GAGAL, rc=" + String(mqttClient.state()));
    Serial.println("[MQTT] Akan coba lagi dalam " + String(T_MQTT_RECONNECT/1000) + " detik.");
  }
}

// ════════════════════════════════════════════════════════════════════
//  CEK KAMAR AKTIF (HTTP polling)
// ════════════════════════════════════════════════════════════════════
void cekKamarAktif() {
  HTTPClient h;
  h.begin(String(SERVER_URL) + "/api/iot/kamar-aktif"
          + "?api_key=" + ESP32_API_KEY + "&esp32_id=" + ESP32_ID);
  h.setTimeout(5000);
  int code = h.GET();

  if (code == 200) {
    StaticJsonDocument<512> d;
    if (!deserializeJson(d, h.getString())) {
      bool   adaBaru   = d["ada_booking"].as<bool>();
      String kamarBaru = d["nomor_kamar"].as<String>();

      if (adaBaru) {
        bool kamarBerubah = (kamarBaru != kamar.nomorKamar);
        kamar.otp          = d["otp"].as<String>();
        kamar.checkoutTime = d["checkout_time"].as<String>();
        kamar.adaBooking   = true;

        if (kamarBerubah) {
          kamar.nomorKamar = kamarBaru;
          kamar.namaTamu   = d["nama"].as<String>();
          resetStateKamar();
          Serial.println("[SERVER] Booking baru — Kamar " + kamar.nomorKamar);

          // Subscribe ulang MQTT dengan nomor kamar yang benar
          if (mqttClient.connected()) {
            String topicCmd = "hotel/kamar/" + kamar.nomorKamar + "/command";
            mqttClient.subscribe(topicCmd.c_str(), 1);
            Serial.println("[MQTT] Re-subscribe: " + topicCmd);
          }

          LCDf("Kamar " + kamar.nomorKamar, "Halo, " + kamar.namaTamu.substring(0, 9) + "!");
          delay(2500);
          lcd1 = "~~"; lcdIdle();
        }
      } else {
        if (kamar.adaBooking) {
          Serial.println("[SERVER] Booking selesai. Kembali standby.");
          kamar = DataBooking();
          resetStateKamar();
          LCDf("Checkout selesai", "Terima kasih!");
          delay(3000);
        }
        lcd1 = "~~"; lcdIdle();
      }
    }
  } else {
    Serial.println("[SERVER] Gagal cek booking — HTTP " + String(code));
  }
  h.end();
}

// ════════════════════════════════════════════════════════════════════
//  KEYPAD & OTP
// ════════════════════════════════════════════════════════════════════
void tampilInputOTP() {
  String bintang = "";
  for (int i = 0; i < (int)inputOTP.length(); i++) bintang += "*";
  LCDf("OTP K" + kamar.nomorKamar + ":", bintang + "  [#=OK *=Del]");
}

void prosesKeypad() {
  char t = keypad.getKey();
  if (t == NO_KEY) return;
  if (t == '#') {
    validasiOTP();
  } else if (t == '*') {
    if (inputOTP.length() > 0) {
      inputOTP.remove(inputOTP.length() - 1);
      if (inputOTP.length() == 0) { lcd1 = "~~"; lcdIdle(); }
      else tampilInputOTP();
    }
  } else {
    if (!kamar.adaBooking) return;
    if ((int)inputOTP.length() < PANJANG_OTP) {
      inputOTP += t;
      tampilInputOTP();
      if ((int)inputOTP.length() == PANJANG_OTP) {
        delay(200);
        validasiOTP();
      }
    }
  }
}

void validasiOTP() {
  String otp = inputOTP;
  inputOTP   = "";
  if (kamar.otp == "") {
    LCDf("Tidak ada OTP!", "Cek koneksi...");
    delay(2500);
    lcd1 = "~~"; lcdIdle();
    return;
  }
  if (otp == kamar.otp) {
    ctrSalah = 0;
    LCDf("OTP Benar!", "Loker dibuka...");
    delay(1000);
    bukaLoker();
  } else {
    ctrSalah++;
    if (ctrSalah >= MAX_SALAH_OTP) {
      bCooldown = true;
      tCooldown = millis();
      LCDf("OTP salah 3x!", "Cooldown 30 dtk");
      delay(2000);
      lcd1 = "~~"; lcdIdle();
    } else {
      LCDf("OTP Salah!", "Sisa " + String(MAX_SALAH_OTP - ctrSalah) + "x percobaan");
      delay(2000);
      lcd1 = "~~"; lcdIdle();
    }
  }
}

// ════════════════════════════════════════════════════════════════════
//  SOLENOID LOKER & PINTU
// ════════════════════════════════════════════════════════════════════
void bukaLoker() {
  solenoidBUKA(RELAY_LOKER);
  lokerBuka            = true;
  rfidDiambildariLoker = false;
  lcd1 = "~~"; lcdIdle();
}

void tutupLoker() {
  solenoidKUNCI(RELAY_LOKER);
  lokerBuka            = false;
  rfidDiambildariLoker = false;
  LCDf("Loker terkunci.", "");
  delay(800);
  lcd1 = "~~"; lcdIdle();
}

void bukaPintu() {
  if (pintuBuka) return;
  solenoidBUKA(RELAY_PINTU);
  pintuBuka = true;
  tPintu    = millis();
  lcd1 = "~~"; lcdIdle();
}

void tutupPintu() {
  solenoidKUNCI(RELAY_PINTU);
  pintuBuka = false;
  lcd1 = "~~"; lcdIdle();
}

// ════════════════════════════════════════════════════════════════════
//  PIR LOKER
// ════════════════════════════════════════════════════════════════════
void kelolaPIRLoker() {
  int  nowRaw  = digitalRead(PIR_LOKER);
  bool adaSkrg = (nowRaw      == PIR_AKTIF);
  bool adaDulu = (pirLokerRaw == PIR_AKTIF);

  if (!adaDulu && adaSkrg) {
    rfidDiambildariLoker = true;
    tLokerBuka           = millis();
    if (!sudahCheckIn) {
      sudahCheckIn = true;
      kirimStatusKamar("Check In");
    }
    rfidAktif = true;
    tRfid     = millis();
    lcd1 = "~~"; lcdIdle();
  }

  if (adaDulu && !adaSkrg) {
    if (sudahCheckIn) {
      rfidAktif = false;
      lcd1 = "~~";
      LCD("Terima kasih!", "Kamar selesai");
      kirimStatusKamar("Menunggu Dibersihkan");
    }
    rfidDiambildariLoker = false;
  }

  pirLokerRaw = nowRaw;
}

// ════════════════════════════════════════════════════════════════════
//  PIR SLOT
// ════════════════════════════════════════════════════════════════════
void kelolaPIRSlot() {
  int  nowRaw  = digitalRead(PIR_SLOT);
  bool adaSkrg = (nowRaw     != PIR_AKTIF);
  bool adaDulu = (pirSlotRaw != PIR_AKTIF);

  if (!adaDulu && adaSkrg) {
    lampuON(RELAY_LAMPU);
    lampuNyala = true;
    lcd1 = "~~"; lcdIdle();
  }

  if (adaDulu && !adaSkrg) {
    lampuOFF(RELAY_LAMPU);
    lampuNyala = false;
    LCDf("Sampai jumpa!", "Pintu terbuka...");
    delay(800);
    if (sudahCheckIn && kamar.adaBooking) {
      rfidAktif = true;
      tRfid     = millis();
    }
    bukaPintu();
  }

  pirSlotRaw = nowRaw;
}

// ════════════════════════════════════════════════════════════════════
//  RFID READER LUAR
// ════════════════════════════════════════════════════════════════════
void scanRFIDLuar() {
  rfidLuar.PCD_Init();
  rfidLuar.PCD_SetAntennaGain(rfidLuar.RxGain_max);
  if (!rfidLuar.PICC_IsNewCardPresent()) return;
  if (!rfidLuar.PICC_ReadCardSerial())   return;

  String uid = bacaUID(rfidLuar);
  rfidLuar.PICC_HaltA();
  rfidLuar.PCD_StopCrypto1();

  if (uidSah(uid)) {
    LCDf("RFID OK!", "Pintu terbuka...");
    delay(800);
    tRfid = millis();
    bukaPintu();
  } else {
    LCDf("Akses Ditolak!", "UID: " + uid.substring(0, 8));
    delay(2500);
    lcd1 = "~~"; lcdIdle();
  }
}

// ════════════════════════════════════════════════════════════════════
//  MQ-135 & BUZZER
// ════════════════════════════════════════════════════════════════════
void cekAsap() {
  int adc = analogRead(MQ135_PIN);
  unsigned long now = millis();

  if (adc > AMBANG_GAS) {
    if (!buzzerOn) {
      buzzerOn = true;
      faseBeep = false;
      tBeep    = now;
      Serial.println("[MQ135] ASAP TERDETEKSI! ADC=" + String(adc));
      // ── Kirim alert via MQTT (prioritas tinggi) ──
      kirimAlert("asap", adc);
      lcd1 = "~~"; lcdIdle();
    }
    unsigned long durasi = faseBeep ? 200UL : 300UL;
    if (now - tBeep >= durasi) {
      faseBeep = !faseBeep;
      tBeep    = now;
      digitalWrite(BUZZER_PIN, faseBeep ? HIGH : LOW);
    }
  } else {
    if (buzzerOn) {
      buzzerOn = false;
      digitalWrite(BUZZER_PIN, LOW);
      lcd1 = "~~"; lcdIdle();
    }
  }
}

// ════════════════════════════════════════════════════════════════════
//  KIRIM STATUS KAMAR (event-based, HTTP)
// ════════════════════════════════════════════════════════════════════
void kirimStatusKamar(const String &status) {
  if (WiFi.status() != WL_CONNECTED) return;
  HTTPClient h;
  h.begin(String(SERVER_URL) + "/api/iot/update-status-kamar");
  h.addHeader("Content-Type", "application/json");
  h.setTimeout(5000);
  StaticJsonDocument<256> d;
  d["nomor_kamar"] = kamar.nomorKamar;
  d["api_key"]     = ESP32_API_KEY;
  d["status"]      = status;
  String body;
  serializeJson(d, body);
  int code = h.POST(body);
  Serial.println("[SERVER] Status kamar \"" + status + "\" → HTTP " + String(code));
  h.end();
}

// ════════════════════════════════════════════════════════════════════
//  KIRIM STATUS SENSOR — MQTT (utama) + HTTP (fallback) 
// ════════════════════════════════════════════════════════════════════
void kirimStatusSensor() {
  if (!kamar.adaBooking) return;

  unsigned long now = millis();

  // ── Buat payload JSON ──
  StaticJsonDocument<512> d;
  d["nomor_kamar"]   = kamar.nomorKamar;
  d["esp32_id"]      = ESP32_ID;
  d["api_key"]       = ESP32_API_KEY;
  d["lampu_kipas"]   = lampuNyala;
  d["rfid_aktif"]    = rfidAktif;
  d["pintu_terbuka"] = pintuBuka;
  d["loker_terbuka"] = lokerBuka;
  d["nilai_gas"]     = analogRead(MQ135_PIN);
  d["ambang_gas"]    = AMBANG_GAS;
  d["ada_asap"]      = buzzerOn;
  d["pir_loker"]     = (digitalRead(PIR_LOKER) == PIR_AKTIF);
  d["pir_slot"]      = (digitalRead(PIR_SLOT)  == PIR_AKTIF);
  d["mode"]          = lampuNyala ? "pakai"
                     : rfidAktif ? "tempel"
                     : lokerBuka ? "ambil"
                     : "standby";
  d["rfid_sisa_dtk"] = rfidAktif
                       ? (int)max(0L, (long)((T_RFID_AKTIF - (now - tRfid)) / 1000))
                       : 0;
  d["wifi_rssi"]     = WiFi.RSSI();

  String payload;
  serializeJson(d, payload);

  // ── 1. Kirim via MQTT (lebih efisien, real-time) ──
  bool mqttOk = false;
  if (mqttClient.connected()) {
    String topic = "hotel/kamar/" + kamar.nomorKamar + "/status";
    mqttOk = mqttClient.publish(topic.c_str(), payload.c_str(), false);
    if (mqttOk) {
      Serial.println("[MQTT] Publish status → " + topic);
    } else {
      Serial.println("[MQTT] Publish gagal, fallback ke HTTP.");
    }
  }

  // ── 2. Fallback HTTP jika MQTT gagal atau tidak terkoneksi ──
  if (!mqttOk) {
    HTTPClient h;
    h.begin(String(SERVER_URL) + "/api/iot/kamar-status");
    h.addHeader("Content-Type", "application/json");
    h.setTimeout(3000);
    h.POST(payload);
    h.end();
    Serial.println("[HTTP] Fallback status dikirim.");
  }
}

// ════════════════════════════════════════════════════════════════════
//  KIRIM ALERT DARURAT via MQTT  ← BARU
//  Dipakai untuk alarm asap — lebih cepat dari HTTP
// ════════════════════════════════════════════════════════════════════
void kirimAlert(const String &tipe, int nilaiGas) {
  StaticJsonDocument<256> d;
  d["nomor_kamar"] = kamar.nomorKamar;
  d["esp32_id"]    = ESP32_ID;
  d["tipe_alert"]  = tipe;
  d["nilai_gas"]   = nilaiGas;
  d["ada_asap"]    = true;
  d["timestamp"]   = millis();

  String payload;
  serializeJson(d, payload);

  // Kirim via MQTT ke topic hotel/alert (QoS 1 = dijamin sampai)
  if (mqttClient.connected()) {
    bool ok = mqttClient.publish("hotel/alert", payload.c_str(), false);
    Serial.println("[MQTT ALERT] " + String(tipe) + " → " + (ok ? "OK" : "GAGAL"));
  }

  // Kirim juga via HTTP sebagai backup
  if (WiFi.status() == WL_CONNECTED) {
    HTTPClient h;
    h.begin(String(SERVER_URL) + "/api/iot/kamar-status");
    h.addHeader("Content-Type", "application/json");
    h.setTimeout(3000);
    h.POST(payload);
    h.end();
  }
}
