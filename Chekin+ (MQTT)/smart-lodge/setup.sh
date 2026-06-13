#!/bin/bash
# ╔══════════════════════════════════════════════════════════════╗
# ║  SMART-LODGE — Setup Script Ubuntu Server                   ║
# ║  Jalankan dengan: bash setup.sh                             ║
# ║  Pastikan sudah SSH ke Ubuntu VirtualBox sebelumnya         ║
# ╚══════════════════════════════════════════════════════════════╝

set -e  # Hentikan script jika ada error

# ── Warna untuk output ─────────────────────────────────────────
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
RED='\033[0;31m'
NC='\033[0m'

ok()   { echo -e "${GREEN}[OK]${NC} $1"; }
info() { echo -e "${YELLOW}[>>]${NC} $1"; }
err()  { echo -e "${RED}[!!]${NC} $1"; }

echo ""
echo "╔══════════════════════════════════════════════════════════╗"
echo "║          SMART-LODGE SETUP — Ubuntu Server               ║"
echo "╚══════════════════════════════════════════════════════════╝"
echo ""

# ─────────────────────────────────────────────────────────────────
# TAHAP 1: Update sistem
# ─────────────────────────────────────────────────────────────────
info "TAHAP 1: Update sistem..."
sudo apt-get update -qq
sudo apt-get upgrade -y -qq
ok "Sistem diperbarui."

# ─────────────────────────────────────────────────────────────────
# TAHAP 2: Install PostgreSQL
# ─────────────────────────────────────────────────────────────────
info "TAHAP 2: Install PostgreSQL..."
sudo apt-get install -y postgresql postgresql-contrib
sudo systemctl enable postgresql
sudo systemctl start postgresql
ok "PostgreSQL terinstall dan berjalan."

# Buat database dan user
info "Membuat database dan user PostgreSQL..."
sudo -u postgres psql -c "CREATE USER hoteluser WITH PASSWORD 'hotelpassword123';" 2>/dev/null || \
  echo "  (user sudah ada, skip)"
sudo -u postgres psql -c "CREATE DATABASE checkin_hotels OWNER hoteluser;" 2>/dev/null || \
  echo "  (database sudah ada, skip)"
sudo -u postgres psql -c "GRANT ALL PRIVILEGES ON DATABASE checkin_hotels TO hoteluser;"
ok "Database 'checkin_hotels' dan user 'hoteluser' siap."

# ─────────────────────────────────────────────────────────────────
# TAHAP 3: Install Mosquitto (MQTT Broker)
# ─────────────────────────────────────────────────────────────────
info "TAHAP 3: Install Mosquitto MQTT Broker..."
sudo apt-get install -y mosquitto mosquitto-clients

# Konfigurasi Mosquitto: izinkan koneksi tanpa autentikasi (untuk lab)
sudo bash -c 'cat > /etc/mosquitto/conf.d/hotel.conf << EOF
listener 1883
allow_anonymous true

# Log koneksi
log_type all
log_dest file /var/log/mosquitto/mosquitto.log
EOF'

sudo systemctl enable mosquitto
sudo systemctl restart mosquitto
ok "Mosquitto MQTT Broker berjalan di port 1883."

# Test broker
info "Test Mosquitto..."
mosquitto_pub -h localhost -t test/ping -m "hello" -q 0 && ok "Broker OK." || err "Broker gagal."

# ─────────────────────────────────────────────────────────────────
# TAHAP 4: Install Python & dependencies
# ─────────────────────────────────────────────────────────────────
info "TAHAP 4: Install Python dan dependencies..."
sudo apt-get install -y python3 python3-pip python3-venv

# Buat virtual environment
PROJECT_DIR="/home/$USER/smart-lodge"
mkdir -p "$PROJECT_DIR"

python3 -m venv "$PROJECT_DIR/venv"
source "$PROJECT_DIR/venv/bin/activate"

# Install library
pip install --upgrade pip -q
pip install flask psycopg2-binary paho-mqtt gunicorn -q

ok "Python dan library terinstall."

# ─────────────────────────────────────────────────────────────────
# TAHAP 5: Install Nginx
# ─────────────────────────────────────────────────────────────────
info "TAHAP 5: Install Nginx..."
sudo apt-get install -y nginx

# Konfigurasi Nginx sebagai reverse proxy ke Flask
sudo bash -c "cat > /etc/nginx/sites-available/smart-lodge << 'EOF'
server {
    listen 80;
    server_name _;

    # Proxy ke Flask/Gunicorn
    location / {
        proxy_pass         http://127.0.0.1:5000;
        proxy_set_header   Host              \$host;
        proxy_set_header   X-Real-IP         \$remote_addr;
        proxy_set_header   X-Forwarded-For   \$proxy_add_x_forwarded_for;
        proxy_set_header   X-Forwarded-Proto \$scheme;
        proxy_connect_timeout 30s;
        proxy_send_timeout    30s;
        proxy_read_timeout    30s;
    }

    # File statis langsung dari Nginx (lebih cepat)
    location /static/ {
        alias $PROJECT_DIR/static/;
        expires 7d;
    }
}
EOF"

# Aktifkan konfigurasi
sudo ln -sf /etc/nginx/sites-available/smart-lodge /etc/nginx/sites-enabled/
sudo rm -f /etc/nginx/sites-enabled/default  # hapus konfigurasi default

# Test konfigurasi Nginx
sudo nginx -t && ok "Konfigurasi Nginx valid." || err "Konfigurasi Nginx error!"
sudo systemctl enable nginx
sudo systemctl restart nginx
ok "Nginx berjalan sebagai reverse proxy."

# ─────────────────────────────────────────────────────────────────
# TAHAP 6: Setup systemd service untuk Flask app
# ─────────────────────────────────────────────────────────────────
info "TAHAP 6: Setup systemd service..."

sudo bash -c "cat > /etc/systemd/system/smart-lodge.service << EOF
[Unit]
Description=Smart-Lodge Hotel Flask App
After=network.target postgresql.service mosquitto.service
Requires=postgresql.service

[Service]
User=$USER
Group=$USER
WorkingDirectory=$PROJECT_DIR
Environment=\"PATH=$PROJECT_DIR/venv/bin\"
Environment=\"DB_NAME=checkin_hotels\"
Environment=\"DB_USER=hoteluser\"
Environment=\"DB_PASSWORD=hotelpassword123\"
Environment=\"DB_HOST=localhost\"
Environment=\"DB_PORT=5432\"
Environment=\"MQTT_BROKER=localhost\"
Environment=\"MQTT_PORT=1883\"
ExecStart=$PROJECT_DIR/venv/bin/gunicorn \\
    --workers 3 \\
    --bind 127.0.0.1:5000 \\
    --timeout 60 \\
    --access-logfile $PROJECT_DIR/logs/access.log \\
    --error-logfile  $PROJECT_DIR/logs/error.log \\
    app:app
Restart=always
RestartSec=5

[Install]
WantedBy=multi-user.target
EOF"

# Buat folder logs
mkdir -p "$PROJECT_DIR/logs"

sudo systemctl daemon-reload
ok "Systemd service 'smart-lodge' terdaftar."

# ─────────────────────────────────────────────────────────────────
# TAHAP 7: Firewall (izinkan port yang dibutuhkan)
# ─────────────────────────────────────────────────────────────────
info "TAHAP 7: Konfigurasi firewall..."
sudo ufw allow 22     comment 'SSH'       2>/dev/null || true
sudo ufw allow 80     comment 'HTTP/Nginx' 2>/dev/null || true
sudo ufw allow 1883   comment 'MQTT'      2>/dev/null || true
ok "Port 22, 80, 1883 diizinkan."

# ─────────────────────────────────────────────────────────────────
# SELESAI
# ─────────────────────────────────────────────────────────────────
echo ""
echo "╔══════════════════════════════════════════════════════════╗"
echo "║              SETUP SELESAI!                              ║"
echo "╠══════════════════════════════════════════════════════════╣"
echo "║  Langkah selanjutnya:                                    ║"
echo "║  1. Copy file app.py ke: $PROJECT_DIR/                  ║"
echo "║  2. Copy folder templates/ dan static/ ke project dir   ║"
echo "║  3. Jalankan: sudo systemctl start smart-lodge           ║"
echo "║  4. Cek status: sudo systemctl status smart-lodge        ║"
echo "║  5. Cek log: tail -f $PROJECT_DIR/logs/error.log        ║"
echo "╠══════════════════════════════════════════════════════════╣"
echo "║  Layanan yang berjalan:                                  ║"
echo "║  - PostgreSQL  : localhost:5432                          ║"
echo "║  - MQTT Broker : 0.0.0.0:1883                           ║"
echo "║  - Nginx       : 0.0.0.0:80 → Flask:5000                ║"
echo "║  - Flask App   : 127.0.0.1:5000 (via Gunicorn)          ║"
echo "╚══════════════════════════════════════════════════════════╝"

# Tampilkan IP server
echo ""
info "IP server ini:"
ip addr show | grep 'inet ' | grep -v '127.0.0.1' | awk '{print "  " $2}'
echo ""
echo "→ Akses website: http://<IP_DIATAS>"
echo "→ MQTT broker  : <IP_DIATAS>:1883"
echo ""
