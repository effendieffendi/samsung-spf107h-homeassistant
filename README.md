# Samsung SPF-107H jako bezprzewodowy ekran Home Assistanta

Stara ramka na zdjęcia Samsung SPF-107H (1024×600) pokazuje pulpit Home Assistanta, bez kabla
do komputera. Karty układa się myszką w edytorze HA, a ramka sama się odświeża.

*English: turns a Samsung SPF-107H photo frame into a wireless Home Assistant display. A Raspberry Pi
renders a dashboard and sends it over Wi-Fi to an ESP32-S3, which drives the frame as a USB host.*

```
Home Assistant ──> Raspberry Pi ──Wi-Fi──> ESP32-S3 ──USB──> ramka
   (pulpit)       (rysuje JPEG)          (USB host)
```

![Ramka Samsung SPF-107H pokazująca zegar i dane z Home Assistanta](docs/ramka.jpg)

*Działająca ramka. Na zdjęciu wbudowany prosty ekran, który pojawia się też, gdy pulpit HA nie działa.*

## Zawartość

| Katalog | Co to jest |
|---|---|
| `esphome/` | firmware ESP32-S3: komponent ESPHome `samsung_spf` |
| `pi/` | program rysujący ekran i instalator usługi |
| `home-assistant/` | przykładowy pulpit |
| `docs/protokol.md` | opis protokołu Mini Monitor |
| `lcd4linux/` | osobny, poprawiony sterownik LCD4Linux (kabel) |

## Sprzęt

- ramka Samsung SPF-107H z własnym zasilaczem 12 V
- płytka ESP32-S3, min. 4 MB flash (sprawdzone na wersji 16 MB flash / 8 MB PSRAM)
- przejściówka USB OTG
- Raspberry Pi lub inny komputer z Debianem

### 5 V na porcie ramki

Ramka wykrywa połączenie dopiero, gdy ma 5 V na kablu USB, a wiele płytek ESP32-S3 nie podaje
go na porcie USB. Objaw: ESP32 działa, ale ramka nie reaguje. Rozwiązania:

- przejściówka OTG z wejściem zasilania, albo
- zlutowanie zworki **USB-OTG** na spodzie płytki (jeśli ją ma) i zasilanie z pinów 5V/GND

⚠️ Po zlutowaniu zworki nie podłączaj tego portu do komputera, gdy płytka ma zewnętrzne
zasilanie. Używaj jednego źródła 5 V naraz.

## Instalacja

### 1. ESP32-S3

1. Skopiuj zawartość `esphome/` do katalogu konfiguracji ESPHome.
2. W `secrets.yaml` ustaw `wifi_ssid` i `wifi_password`, a w `ramka.yaml` rozmiar flash.
3. Wgraj firmware. Port USB podłączony do ramki nie może być jednocześnie podłączony do komputera.
4. Podłącz ramkę. Powinna pokazać **„Czekam na obraz”**.

### 2. Home Assistant

1. Utwórz pulpit o adresie `ramka-spf107` i wklej `home-assistant/pulpit.yaml` z własnymi encjami.
2. Każda zakładka tego pulpitu to osobny panel. Ramka pokazuje je po kolei, co `RAMKA_ZMIANA` sekund
   (0 wyłącza zmianę). Nowe zakładki włącza do pokazu sama, podwidoki pomija.
3. Utwórz token dostępu o długim okresie ważności, najlepiej dla osobnego użytkownika bez praw administratora.

### 3. Raspberry Pi

```bash
cd pi
cp ramka.env.przyklad ramka.env
nano ramka.env
sudo bash instaluj.sh
```

Pi musi mieć dostęp do ESP32 na porcie TCP 8080 i do Home Assistanta. Przy osobnych VLAN-ach
może być potrzebna reguła w zaporze.

## Diagnostyka

```bash
journalctl -u ramka -f                 # co robi program
curl http://ramka.local:8080/status    # co widzi ESP32
```

| Objaw | Przyczyna |
|---|---|
| ramka nie reaguje, `"ramka":false` | brak 5 V na USB, kabel albo przejściówka |
| „Czekam na obraz” | ESP32 nie dostaje obrazu: usługa na Pi albo zapora |
| prosty ekran zamiast pulpitu | zły token, zły adres pulpitu albo brak Chromium |

## Ograniczenia

- ESP32-S3 ma USB Full Speed (12 Mb/s): wystarcza na pulpit, nie na wideo
- ramka tylko wyświetla, nie ma dotyku; karty niemieszczące się na ekranie są ucięte
- `POST /obraz` jest domyślnie bez hasła; w niezaufanej sieci ustaw `key` w `ramka.yaml`
  i `RAMKA_KLUCZ` w `ramka.env`
- inne modele SPF mają inne identyfikatory i nie są obsługiwane

## Stan

Tor Raspberry Pi → ESP32-S3 → ramka działa na jednym egzemplarzu SPF-107H, razem
z przewijanymi panelami pulpitu z Home Assistanta 2026.12. `instaluj.sh` łączy kroki z osobnych skryptów
i w tej postaci sprawdzono go tylko na sucho.

## Źródła

Protokół ustalono dzięki projektom [LCD4Linux](https://github.com/TangoCash/lcd4linux),
[SamsungFrame](https://github.com/diepeterpan/SamsungFrame),
[samsung-photo-frame-ctrl](https://github.com/Gekkio/samsung-photo-frame-ctrl),
[pyframe](http://pyframe.blogspot.com/2011/12/pyframebasic-program_15.html) i
[minimon](https://pmeerw.net/projects/minimon/). Pomysł z ESP32-S3 jako hostem USB:
[OpenGate](https://github.com/Utzel-Butzel/OpenGate).

## Licencja

[GNU GPL v3](LICENSE). Wyjątek: `lcd4linux/drv_SamsungSPF.c` pochodzi z projektu LCD4Linux i pozostaje
na licencji GPL v2 lub nowszej, zgodnie z nagłówkiem pliku.
