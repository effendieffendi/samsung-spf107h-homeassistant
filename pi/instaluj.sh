#!/bin/bash
# Instaluje usluge ramki na Raspberry Pi / Debianie.
#   1. cp ramka.env.przyklad ramka.env   i uzupelnij ustawienia
#   2. sudo bash instaluj.sh
set -euo pipefail
cd "$(dirname "$0")"
[ "$(id -u)" = 0 ] || { echo "Uruchom przez: sudo bash $0"; exit 1; }
[ -f ramka.env ] || { echo "Najpierw: cp ramka.env.przyklad ramka.env  i uzupelnij ustawienia"; exit 1; }
ust() { sed -n "s/^$1=//p" ramka.env | tail -1; }

TOKEN_FILE=/etc/ramka.token
if [ ! -s "$TOKEN_FILE" ]; then
    read -rsp "Token z Home Assistanta (nie bedzie widoczny): " TOKEN; echo
    TOKEN="$(printf %s "$TOKEN" | tr -d '[:space:]')"
    [ -n "$TOKEN" ] || { echo "Pusty token, przerywam."; exit 1; }
    ( umask 077; printf %s "$TOKEN" > "$TOKEN_FILE" )
    unset TOKEN
fi

PAKIETY="python3-pil fonts-roboto-unhinted fonts-dejavu-core"
[ -n "$(ust RAMKA_ESP)" ] || PAKIETY="$PAKIETY python3-usb"
apt-get update -qq || echo "Uwaga: apt update zglosil blad, probuje dalej"
apt-get install -y -qq $PAKIETY >/dev/null
if [ -n "$(ust RAMKA_PULPIT)" ] && ! command -v chromium >/dev/null && ! command -v chromium-browser >/dev/null; then
    echo "Instaluje Chromium..."
    apt-get install -y -qq chromium >/dev/null || apt-get install -y -qq chromium-browser >/dev/null
fi

install -m 755 ramka.py /usr/local/bin/ramka.py
install -m 600 ramka.env /etc/ramka.env
{
    cat <<'EOF'
[Unit]
Description=Ekran Home Assistanta na ramce Samsung SPF-107H
After=network-online.target
Wants=network-online.target
StartLimitIntervalSec=0

[Service]
EnvironmentFile=/etc/ramka.env
Environment=PYTHONUNBUFFERED=1
Environment=HOME=/run/ramka
LoadCredential=token:/etc/ramka.token
RuntimeDirectory=ramka
ExecStart=/usr/bin/python3 /usr/local/bin/ramka.py
Restart=always
RestartSec=5
EOF
    # po USB program potrzebuje dostepu do urzadzenia, przez Wi-Fi nie
    [ -z "$(ust RAMKA_ESP)" ] || echo "DynamicUser=yes"
    printf '\n[Install]\nWantedBy=multi-user.target\n'
} > /etc/systemd/system/ramka.service
systemctl daemon-reload
systemctl enable ramka
systemctl restart ramka
echo "Gotowe. Podglad: journalctl -u ramka -f"
