# Smart-Lodge: Hotel Self-Service IoT System
## Panduan Lengkap Deployment (VirtualBox Ubuntu + MQTT + PostgreSQL + Nginx)

---

## Arsitektur Sistem (Setelah Upgrade)

```
[Tamu/Browser]
      │ HTTP port 80
      ▼
  [Nginx]  ← reverse proxy
      │ HTTP 127.0.0.1:5000
      ▼
  [Flask + Gunicorn]
      │                    │
      ▼                    ▼
[PostgreSQL]        [Mosquitto MQTT]
  port 5432           port 1883
                          │
                    ┌─────┴─────┐
                    ▼           ▼
               [ESP32]     [Dashboard]
          (publish/subscribe)  (subscribe)
```

---

## Struktur File Project

```
smart-lodge/
├── app.py                    ← Backend Flask (PostgreSQL + MQTT)
├── requirements.txt          ← Dependensi Python
├── setup.sh                  ← Script setup otomatis Ubuntu
├── README.md                 ← File ini
├── esp32/
│   └── esp32_hotel_kamar_v8_mqtt.ino  ← Firmware ESP32 (+ MQTT)
├── templates/                ← HTML (tidak berubah dari v7)
│   ├── admin/
│   │   ├── base_admin.html
│   │   ├── dashboard.html
│   │   ├── data_booking.html
│   │   ├── iot_monitor.html
│   │   ├── login.html
│   │   └── room_status.html
│   ├── base.html
│   ├── booking.html
│   ├── booking_success.html
│   ├── daftar_kamar.html
│   ├── data_booking.html
│   ├── home.html
│   ├── notifikasi.html
│   └── payment.html
├── static/                   ← CSS/JS (tidak berubah dari v7)
│   ├── css/
│   └── js/
└── logs/                     ← Dibuat otomatis oleh setup.sh
```

---

## Perubahan dari Versi Sebelumnya

| Komponen | Sebelum (v7) | Sesudah (v8) |
|---|---|---|
| Database | SQLite | **PostgreSQL** |
| MQTT | Tidak ada | **Mosquitto + paho-mqtt** |
| Web Server | Flask dev server | **Nginx + Gunicorn** |
| ESP32 | HTTP only | **MQTT + HTTP fallback** |
| Deployment | `python app.py` | **systemd service** |

---

## LANGKAH 1: Persiapan VirtualBox Ubuntu

### 1.1 Setting Network Adapter
Di VirtualBox, sebelum menyalakan VM:
1. Pilih VM Ubuntu → **Settings → Network**
2. Adapter 1 → **Bridged Adapter**
3. Name → pilih adapter WiFi/LAN laptop kamu
4. Klik OK, nyalakan VM

### 1.2 Cek IP Ubuntu
Di terminal Ubuntu:
```bash
ip addr show
# Cari baris: inet 192.168.x.x
# Catat IP ini! Akan dipakai di konfigurasi ESP32
```

### 1.3 SSH ke Ubuntu (opsional, lebih nyaman)
Di terminal laptop:
```bash
ssh username@192.168.x.x
```

---

## LANGKAH 2: Jalankan Script Setup Otomatis

```bash
# Upload setup.sh ke Ubuntu (dari laptop)
scp setup.sh username@192.168.x.x:~/

# SSH ke Ubuntu, lalu jalankan
ssh username@192.168.x.x
chmod +x setup.sh
bash setup.sh
```

Script ini otomatis menginstall dan mengkonfigurasi:
- PostgreSQL + database + user
- Mosquitto MQTT Broker
- Python + virtual environment + library
- Nginx + konfigurasi reverse proxy
- Systemd service untuk Flask

---

## LANGKAH 3: Deploy Aplikasi Flask

```bash
# Buat folder project
mkdir -p ~/smart-lodge

# Upload semua file dari laptop ke Ubuntu
# Jalankan dari laptop (bukan dari dalam SSH):
scp -r app.py requirements.txt templates/ static/ username@192.168.x.x:~/smart-lodge/

# Kembali ke SSH Ubuntu
# Install dependensi
cd ~/smart-lodge
source venv/bin/activate
pip install -r requirements.txt

# Test jalankan dulu secara manual
python app.py
# Jika tidak ada error, Ctrl+C lalu lanjut
```

---

## LANGKAH 4: Jalankan sebagai Service

```bash
# Start service
sudo systemctl start smart-lodge

# Cek status
sudo systemctl status smart-lodge

# Lihat log jika ada error
tail -f ~/smart-lodge/logs/error.log

# Jika sudah OK, enable agar auto-start saat reboot
sudo systemctl enable smart-lodge
```

---

## LANGKAH 5: Test Sistem

### 5.1 Test Website
Buka browser di laptop:
```
http://192.168.x.x
```
(ganti dengan IP Ubuntu kamu, tanpa port)

### 5.2 Test MQTT Broker
Di terminal Ubuntu:
```bash
# Terminal 1: subscribe (mendengarkan)
mosquitto_sub -h localhost -t hotel/kamar/# -v

# Terminal 2: publish (mengirim test)
mosquitto_pub -h localhost -t hotel/kamar/101/status \
  -m '{"lampu_kipas":1,"ada_asap":0,"nilai_gas":200}'
```
Terminal 1 harus menampilkan pesan yang dikirim Terminal 2.

### 5.3 Test PostgreSQL
```bash
# Masuk ke psql
psql -U hoteluser -d checkin_hotels -h localhost

# Cek tabel
\dt

# Cek data room_status
SELECT * FROM room_status;

# Keluar
\q
```

### 5.4 Test API ESP32
```bash
# Test endpoint OTP
curl "http://localhost/api/iot/otp?nomor_kamar=101&api_key=esp32-hotel-secret-2024"

# Test endpoint kamar aktif
curl "http://localhost/api/iot/kamar-aktif?api_key=esp32-hotel-secret-2024"
```

---

## LANGKAH 6: Upload Firmware ke ESP32

### 6.1 Install Library di Arduino IDE
Buka Arduino IDE → Tools → Manage Libraries → cari dan install:
- `LiquidCrystal I2C` by Frank de Brabander
- `Keypad` by Mark Stanley
- `MFRC522` by GithubCommunity
- `ArduinoJson` by Benoit Blanchon (versi 6.x)
- **`PubSubClient` by Nick O'Leary** ← yang baru

### 6.2 Konfigurasi di File .ino
Edit bagian konfigurasi di awal file:
```cpp
const char* WIFI_SSID     = "NAMA_WIFI_KAMU";
const char* WIFI_PASSWORD = "PASSWORD_WIFI_KAMU";
const char* SERVER_URL    = "http://192.168.x.x";   // IP Ubuntu
const char* MQTT_SERVER   = "192.168.x.x";          // IP Ubuntu (sama)
```

### 6.3 Upload ke ESP32
1. Sambungkan ESP32 ke laptop via USB
2. Pilih Board: **ESP32 Dev Module**
3. Pilih Port yang benar
4. Upload (Ctrl+U)
5. Buka Serial Monitor (115200 baud)
6. Pastikan muncul: `[MQTT] Terhubung ke broker`

---

## LANGKAH 7: Verifikasi Integrasi MQTT

Saat ESP32 terhubung dan ada booking aktif:

**Di Serial Monitor ESP32:**
```
[MQTT] Terhubung ke broker 192.168.x.x:1883
[MQTT] Subscribe: hotel/kamar/101/command
[MQTT] Publish status → hotel/kamar/101/status
```

**Di terminal Ubuntu (monitor MQTT):**
```bash
mosquitto_sub -h localhost -t hotel/# -v
# Output:
hotel/kamar/101/status {"lampu_kipas":0,"rfid_aktif":0,"nilai_gas":150,...}
```

**Test kirim perintah dari server ke ESP32:**
```bash
mosquitto_pub -h localhost -t hotel/kamar/101/command \
  -m '{"cmd":"buka_loker","from":"test"}'
# ESP32 akan membuka loker!
```

---

## Monitoring & Troubleshooting

### Cek status semua service
```bash
sudo systemctl status smart-lodge   # Flask app
sudo systemctl status nginx          # Web server
sudo systemctl status postgresql     # Database
sudo systemctl status mosquitto      # MQTT broker
```

### Lihat log real-time
```bash
# Log Flask
tail -f ~/smart-lodge/logs/error.log

# Log Nginx
sudo tail -f /var/log/nginx/error.log

# Log MQTT
sudo tail -f /var/log/mosquitto/mosquitto.log

# Log PostgreSQL
sudo tail -f /var/log/postgresql/postgresql-*.log
```

### Restart service setelah edit kode
```bash
sudo systemctl restart smart-lodge
```

### Reset database (HATI-HATI: hapus semua data!)
```bash
sudo -u postgres psql -c "DROP DATABASE checkin_hotels;"
sudo -u postgres psql -c "CREATE DATABASE checkin_hotels OWNER hoteluser;"
# Lalu restart Flask agar init_db() dijalankan ulang
sudo systemctl restart smart-lodge
```

---

## Topic MQTT Lengkap

| Topic | Arah | Payload | Keterangan |
|---|---|---|---|
| `hotel/kamar/{nomor}/status` | ESP32 → Server | JSON sensor | Telemetri tiap 5 detik |
| `hotel/kamar/{nomor}/command` | Server → ESP32 | `{"cmd":"..."}` | Perintah dari admin |
| `hotel/alert` | ESP32 → Server | JSON alert | Alarm asap/darurat |

### Perintah yang didukung (cmd):
| cmd | Efek di ESP32 |
|---|---|
| `buka_loker` | Buka solenoid loker |
| `kunci_loker` | Kunci solenoid loker |
| `buka_pintu` | Buka solenoid pintu |
| `kunci_pintu` | Kunci solenoid pintu |
| `reset` | Reset seluruh state sistem |

---

## Kredensial Default

| Layanan | Detail |
|---|---|
| Admin dashboard | username: `admin` / password: `gacorbismillah` |
| PostgreSQL | user: `hoteluser` / password: `hotelpassword123` / db: `checkin_hotels` |
| ESP32 API Key | `esp32-hotel-secret-2024` |
| MQTT | Tanpa autentikasi (mode lab) |
