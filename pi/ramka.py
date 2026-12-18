#!/usr/bin/env python3
"""Ekran Home Assistanta na ramce Samsung SPF-107H (Mini Monitor, 1024x600).

Bez RAMKA_ESP wysyla obraz po USB, z RAMKA_ESP=http://adres:8080 przez ESP32-S3.
Z RAMKA_PULPIT=sciezka pokazuje wtedy pulpit Home Assistanta."""
import io, json, os, shutil, subprocess, sys, threading, time, urllib.error, urllib.request
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

URL = os.environ.get("HA_URL", "http://homeassistant.local:8123")
OK_FILE = os.environ.get("OK_FILE", "/run/ramka/ok")
ODCZYT_HA = 30      # co ile sekund pytac HA
POWTORZ = 2         # co ile sekund powtarzac obraz (ramka tego potrzebuje)
W, H = 1024, 600

# ---------------------------------------------------------------- dane z HA
# Encje ekranu zapasowego; pusta = na kafelku bedzie kreska
TEMP_ZEWN = os.environ.get("ENCJA_TEMP_ZEWN", "")
TEMP_DOM = os.environ.get("ENCJA_TEMP_DOM", "")
WODA = os.environ.get("ENCJA_WODA", "")
PM25 = os.environ.get("ENCJA_PM25", "")
DRZWI = os.environ.get("ENCJA_DRZWI", "")
BRAMA = os.environ.get("ENCJA_BRAMA", "")
POGODA = os.environ.get("ENCJA_POGODA", "")
ENCJE = [TEMP_ZEWN, TEMP_DOM, WODA, PM25, DRZWI, BRAMA, POGODA]

dane = {"stany": {}, "czas": None, "blad": False}


def stan(encja, token):
    if not encja:
        return None
    r = urllib.request.Request(f"{URL}/api/states/{encja}", headers={"Authorization": f"Bearer {token}"})
    try:
        with urllib.request.urlopen(r, timeout=5) as o:
            s = json.load(o)["state"]
            return None if s in ("unknown", "unavailable") else s
    except urllib.error.HTTPError as e:
        if e.code == 404:
            return None
        raise


def czytaj_ha(token):
    global dane
    while True:
        try:
            dane = {"stany": {e: stan(e, token) for e in ENCJE}, "czas": time.strftime("%H:%M"), "blad": False}
        except Exception as e:
            if not dane["blad"]:
                print(f"Blad polaczenia z HA: {e}", flush=True)
            # bez starych wartosci, zeby nie udawaly aktualnych
            dane = {"stany": {}, "czas": dane["czas"], "blad": True}
        time.sleep(ODCZYT_HA)


# ---------------------------------------------------------------- rysowanie
TLO, KARTA = (13, 17, 28), (27, 34, 52)
BIEL, SZARY = (242, 245, 250), (150, 161, 184)
ZIEL, ZOLT, CZERW, NIEB = (74, 201, 126), (245, 190, 70), (240, 92, 92), (92, 168, 255)
DNI = ["poniedziałek", "wtorek", "środa", "czwartek", "piątek", "sobota", "niedziela"]
MIES = ["stycznia", "lutego", "marca", "kwietnia", "maja", "czerwca", "lipca",
        "sierpnia", "września", "października", "listopada", "grudnia"]
NIEBO = {"clear-night": "bezchmurnie", "cloudy": "pochmurno", "fog": "mgła", "hail": "grad",
         "lightning": "burza", "lightning-rainy": "burza z deszczem", "partlycloudy": "częściowe zachmurzenie",
         "pouring": "ulewa", "rainy": "deszcz", "snowy": "śnieg", "snowy-rainy": "deszcz ze śniegiem",
         "sunny": "słonecznie", "windy": "wietrznie", "windy-variant": "wietrznie", "exceptional": "ostrzeżenie"}
_f = {}


def font(rozmiar, gruby=False):
    k = (rozmiar, gruby)
    if k not in _f:
        nazwy = ["Roboto-Medium.ttf", "DejaVuSans-Bold.ttf"] if gruby else ["Roboto-Regular.ttf", "DejaVuSans.ttf"]
        plik = next(p for n in nazwy for p in Path("/usr/share/fonts").rglob(n))
        _f[k] = ImageFont.truetype(str(plik), rozmiar)
    return _f[k]


def liczba(s, miejsca=1):
    try:
        return f"{float(s):.{miejsca}f}".replace(".", ",")
    except (TypeError, ValueError):
        return None


def karta(d, kol, rzad, opis, wartosc, jedn="", kolor=NIEB, dopisek="", w_kolorze=False):
    szer, wys, odst = 320, 174, 16
    x, y = 16 + kol * (szer + odst), 218 + rzad * (wys + odst)
    d.rounded_rectangle((x, y, x + szer, y + wys), 18, fill=KARTA)
    d.rounded_rectangle((x + 20, y + 22, x + 26, y + 46), 3, fill=kolor if wartosc else SZARY)
    d.text((x + 38, y + 34), opis, font=font(26), fill=SZARY, anchor="lm")
    tekst = wartosc or "—"
    rozm = 68
    while d.textlength(tekst, font=font(rozm, True)) + (d.textlength(jedn, font=font(32)) + 10 if jedn else 0) > szer - 40:
        rozm -= 2
    baza = y + (116 if dopisek else 130)
    d.text((x + 20, baza), tekst, font=font(rozm, True), fill=kolor if w_kolorze and wartosc else BIEL, anchor="ls")
    if wartosc and jedn:
        d.text((x + 30 + d.textlength(tekst, font=font(rozm, True)), baza), jedn, font=font(32), fill=SZARY, anchor="ls")
    if dopisek:
        d.text((x + 20, y + 154), dopisek, font=font(22), fill=SZARY, anchor="ls")


def rysuj(dn, t):
    im = Image.new("RGB", (W, H), TLO)
    d = ImageDraw.Draw(im)
    s = dn["stany"].get
    d.text((20, 182), time.strftime("%H:%M", t), font=font(196, True), fill=BIEL, anchor="ls")
    d.text((W - 24, 96), DNI[t.tm_wday], font=font(54, True), fill=BIEL, anchor="rs")
    d.text((W - 24, 144), f"{t.tm_mday} {MIES[t.tm_mon - 1]} {t.tm_year}", font=font(34), fill=SZARY, anchor="rs")
    if dn["blad"]:
        opis, kol = (f"Brak Home Assistanta od {dn['czas']}" if dn["czas"] else "Brak połączenia z Home Assistantem"), CZERW
    else:
        opis, kol = (f"Home Assistant, odczyt {dn['czas']}" if dn["czas"] else "Łączę z Home Assistantem…"), SZARY
    d.text((W - 24, 184), opis, font=font(22), fill=kol, anchor="rs")

    karta(d, 0, 0, "Na dworze", liczba(s(TEMP_ZEWN)), "°C", NIEB, NIEBO.get(s(POGODA), s(POGODA) or ""))
    karta(d, 1, 0, "W domu", liczba(s(TEMP_DOM)), "°C", ZOLT)
    karta(d, 2, 0, "Ciepła woda", liczba(s(WODA), 0), "°C", CZERW)
    pm, pk, po = liczba(s(PM25), 0), ZIEL, ""
    if pm:  # progi polskiego indeksu jakosci powietrza (GIOS)
        v = float(s(PM25))
        po, pk = next((o, k) for g, o, k in [(13, "bardzo dobre", ZIEL), (35, "dobre", ZIEL), (55, "umiarkowane", ZOLT),
                      (75, "dostateczne", ZOLT), (110, "złe", CZERW), (1e9, "bardzo złe", CZERW)] if v <= g)
    karta(d, 0, 1, "Pył PM2,5", pm, "µg/m³", pk, po)
    z = {"locked": ("zamknięty", ZIEL), "unlocked": ("otwarty", ZOLT), "jammed": ("zacięty", CZERW)}
    v = s(DRZWI); o, k = z.get(v, (v, ZOLT))
    karta(d, 1, 1, "Zamek w drzwiach", o, "", k, w_kolorze=True)
    z = {"closed": ("zamknięta", ZIEL), "open": ("otwarta", ZOLT), "opening": ("otwiera się", ZOLT), "closing": ("zamyka się", ZOLT)}
    v = s(BRAMA); o, k = z.get(v, (v, ZOLT))
    karta(d, 2, 1, "Brama", o, "", k, w_kolorze=True)
    return im


def jpeg(im):
    """JPEG, ktory miesci sie w jednym pakiecie 64 KB (tyle sprawdzono na ramce)."""
    for q, podpr in ((95, 0), (92, 0), (88, 0), (84, 0), (78, 0), (70, 0), (60, 0), (60, 2), (45, 2), (30, 2), (15, 2)):
        b = io.BytesIO()
        im.save(b, "JPEG", quality=q, subsampling=podpr)
        if b.tell() <= 65536 - 14:
            break
    return b.getvalue()


# ---------------------------------------------------------------- ramka USB
def pakiet(j):
    n = len(j) + 14
    p = b"\xa5\x5a\x18\x04" + n.to_bytes(4, "little") + b"\x48\x00\x00\x00" + j + b"\xff\x00"
    return p + bytes(-n % 65536)


def polacz():
    import usb.core, usb.util
    if usb.core.find(idVendor=0x04E8, idProduct=0x2036) is None:
        d = usb.core.find(idVendor=0x04E8, idProduct=0x2035)
        if d is None:
            return None
        print("Ramka w trybie Mass Storage, przelaczam", flush=True)
        try:
            d.ctrl_transfer(0x80, 0x06, 0xFE, 0xFE, 0xFE, 1000)
        except usb.core.USBError:
            pass            # ramka od razu znika z USB
        usb.util.dispose_resources(d)
        for _ in range(10):
            time.sleep(1)
            if usb.core.find(idVendor=0x04E8, idProduct=0x2036) is not None:
                break
    d = usb.core.find(idVendor=0x04E8, idProduct=0x2036)
    if d is None:
        return None
    d.set_configuration(1)
    usb.util.claim_interface(d, 0)
    a = bytes(d.ctrl_transfer(0xC0, 0x04, 0, 0, 1, 1000))
    b = bytes(d.ctrl_transfer(0xC0, 0x01, 0, 0, 2, 1000))
    print(f"Ramka polaczona, 0x04 -> {a.hex()}, 0x01 -> {b.hex()}", flush=True)
    return d


def wyslij(d, p):
    for i in range(0, len(p), 16384):
        d.write(0x02, p[i:i + 16384], 5000)
    d.ctrl_transfer(0xC0, 0x01, 0, 0, 2, 1000)


# ---------------------------------------------------------------- ramka przez Wi-Fi
def wyslij_wifi(adres, j):
    """Wysyla obraz do ESP32-S3 i zwraca jego status."""
    r = urllib.request.Request(adres + "/obraz", data=j, method="POST", headers={"Content-Type": "image/jpeg"})
    if os.environ.get("RAMKA_KLUCZ"):
        r.add_header("X-Klucz", os.environ["RAMKA_KLUCZ"])
    with urllib.request.urlopen(r, timeout=15) as o:
        return json.load(o)


# ---------------------------------------------------------------- pulpit HA w Chromium
SKRYPT_LOGOWANIA = """
if (location.origin === %(url)s) {
  localStorage.setItem('hassTokens', JSON.stringify({access_token: %(token)s, token_type: 'Bearer',
    refresh_token: '', expires_in: 315360000, expires: Date.now() + 315360000000,
    hassUrl: %(url)s, clientId: %(url)s + '/'}));
  localStorage.setItem('dockedSidebar', '"always_hidden"');
}
"""
# Chowa pasek HA, odswieza strone po zmianie pulpitu w edytorze i zwraca jej stan.
SKRYPT_STANU = """
(() => {
  const ha = document.querySelector('home-assistant');
  if (!ha) return {etap: location.pathname.startsWith('/auth') ? 'logowanie' : 'start'};
  const hass = ha.hass;
  if (!hass || !hass.connected) return {etap: 'polaczenie'};
  const szukaj = (w, nazwa) => {
    for (const e of w.querySelectorAll('*')) {
      if (e.localName === nazwa) return e;
      if (e.shadowRoot) { const x = szukaj(e.shadowRoot, nazwa); if (x) return x; }
    }
    return null;
  };
  if (!window.__ramka) {
    window.__ramka = true;
    hass.connection.subscribeEvents(() => setTimeout(() => location.reload(), 1500), 'lovelace_updated')
      .catch(() => setTimeout(() => location.reload(), 600000));
  }
  const root = ha.shadowRoot && szukaj(ha.shadowRoot, 'hui-root');
  if (!root || !root.shadowRoot) return {etap: 'pulpit'};
  if (!root.shadowRoot.querySelector('#ramka-styl')) {
    const s = document.createElement('style');
    s.id = 'ramka-styl';
    s.textContent = '.header{display:none!important} #view,hui-view-container{padding-top:0!important;min-height:100vh!important;margin-top:0!important}';
    root.shadowRoot.appendChild(s);
  }
  const widok = root.shadowRoot.querySelector('hui-view');
  return {etap: (widok && widok.childElementCount) || performance.now() > 25000 ? 'gotowe' : 'pulpit'};
})()
"""


# Zakladki pulpitu do pokazania po kolei (bez podwidokow i ukrytych przed tym kontem).
SKRYPT_PANELI = """
(() => {
  const ha = document.querySelector('home-assistant');
  const szukaj = (w) => {
    for (const e of w.querySelectorAll('*')) {
      if (e.localName === 'hui-root') return e;
      if (e.shadowRoot) { const x = szukaj(e.shadowRoot); if (x) return x; }
    }
    return null;
  };
  const root = ha && ha.shadowRoot && szukaj(ha.shadowRoot);
  const views = (root && root.lovelace && root.lovelace.config.views) || [];
  const ja = ha && ha.hass && ha.hass.user && ha.hass.user.id;
  return views.map((v, i) => ({sciezka: String(v.path || i), subview: v.subview, visible: v.visible}))
    .filter((v) => !v.subview && v.visible !== false
      && (!Array.isArray(v.visible) || v.visible.some((u) => u.user === ja)))
    .map((v) => v.sciezka);
})()
"""


class Pulpit:
    """Chromium bez okna, sterowany przez potok (bez otwartego portu)."""

    def __init__(self, sciezka, token, powieksz):
        prog = next((p for p in map(shutil.which, ("chromium", "chromium-browser", "google-chrome")) if p), None)
        if not prog:
            raise RuntimeError("brak programu chromium")
        self.id, self.sesja, self.bufor = 0, None, b""
        profil = os.path.join(os.environ.get("RUNTIME_DIRECTORY", "/tmp"), "chromium")
        shutil.rmtree(profil, ignore_errors=True)
        do_r, self.do = os.pipe()
        self.od, od_w = os.pipe()

        def podepnij():     # Chromium czyta polecenia z 3, a odpowiada na 4
            a, b = os.dup2(do_r, 20), os.dup2(od_w, 21)
            os.dup2(a, 3)
            os.dup2(b, 4)

        opcje = ["--headless=new", "--remote-debugging-pipe", f"--user-data-dir={profil}", "--no-first-run",
                 "--disable-gpu", "--disable-dev-shm-usage", "--disable-extensions", "--disable-background-networking",
                 "--disable-component-update", "--mute-audio", "--hide-scrollbars", "--lang=pl"]
        if os.geteuid() == 0:
            opcje.append("--no-sandbox")
        self.proc = subprocess.Popen([prog, *opcje, "about:blank"], preexec_fn=podepnij, close_fds=False,
                                     stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        os.close(do_r)
        os.close(od_w)
        try:
            cel = self.polecenie("Target.createTarget", url="about:blank")["targetId"]
            self.sesja = self.polecenie("Target.attachToTarget", targetId=cel, flatten=True)["sessionId"]
            self.polecenie("Page.enable")
            self.polecenie("Emulation.setDeviceMetricsOverride", width=round(W / powieksz), height=round(H / powieksz),
                           deviceScaleFactor=powieksz, mobile=False)
            self.polecenie("Emulation.setEmulatedMedia", features=[{"name": "prefers-color-scheme", "value": "dark"},
                                                                  {"name": "prefers-reduced-motion", "value": "reduce"}])
            self.polecenie("Page.addScriptToEvaluateOnNewDocument",
                           source=SKRYPT_LOGOWANIA % {"url": json.dumps(URL.rstrip("/")), "token": json.dumps(token)})
            self.polecenie("Page.navigate", url=f"{URL.rstrip('/')}/{sciezka.strip('/')}")
        except Exception:
            self.zamknij()
            raise

    def polecenie(self, metoda, **parametry):
        import select
        self.id += 1
        m = {"id": self.id, "method": metoda, "params": parametry}
        if self.sesja:
            m["sessionId"] = self.sesja
        os.write(self.do, json.dumps(m).encode() + b"\0")
        koniec = time.monotonic() + 40
        while True:
            while b"\0" in self.bufor:
                kawalek, self.bufor = self.bufor.split(b"\0", 1)
                o = json.loads(kawalek)
                if o.get("id") == self.id:
                    if "error" in o:
                        raise RuntimeError(f"{metoda}: {o['error'].get('message')}")
                    return o["result"]
            if not select.select([self.od], [], [], max(0, koniec - time.monotonic()))[0]:
                raise RuntimeError(f"{metoda}: Chromium nie odpowiada")
            d = os.read(self.od, 1 << 20)
            if not d:
                raise RuntimeError("Chromium sie zamknal")
            self.bufor += d

    def etap(self):
        w = self.polecenie("Runtime.evaluate", expression=SKRYPT_STANU, returnByValue=True)
        return (w["result"].get("value") or {"etap": "start"})["etap"]

    def panele(self):
        w = self.polecenie("Runtime.evaluate", expression=SKRYPT_PANELI, returnByValue=True)
        return w["result"].get("value") or []

    def przejdz(self, pulpit, panel):
        cel = json.dumps(f"/{pulpit}/{panel}")
        self.polecenie("Runtime.evaluate", expression=f"history.replaceState(null, '', {cel});"
                       "window.dispatchEvent(new CustomEvent('location-changed', {detail: {replace: true}}))")

    def obraz(self):
        import base64
        d = self.polecenie("Page.captureScreenshot", format="png")["data"]
        im = Image.open(io.BytesIO(base64.b64decode(d))).convert("RGB")
        return im if im.size == (W, H) else im.resize((W, H), Image.LANCZOS)

    def zamknij(self):
        self.proc.kill()
        self.proc.wait()
        os.close(self.do)
        os.close(self.od)


def kropki(im, nr, ile):
    """Znaczniki na dole ekranu: ktory panel z ilu."""
    d = ImageDraw.Draw(im)
    x = W // 2 - (ile - 1) * 10
    for i in range(ile):
        p = 5 if i == nr else 3
        d.ellipse((x + i * 20 - p, H - 12 - p, x + i * 20 + p, H - 12 + p), fill=BIEL if i == nr else SZARY)


class ObrazPulpitu:
    """Oddaje obraz pulpitu; gdy go nie ma, zwraca None i rysujemy ekran zapasowy."""
    OPISY = {"logowanie": "HA odrzucil token", "polaczenie": "HA nie odpowiada", "start": "strona sie laduje",
             "pulpit": "pulpit sie nie laduje - sprawdz, czy istnieje i czy to konto go widzi"}

    def __init__(self, sciezka, token, powieksz, zmiana=0.0):
        self.pulpit, self.zmiana, self.panel, self.od_panelu = sciezka.strip("/").split("/")[0], zmiana, None, 0.0
        self.arg, self.p, self.od, self.ostatni, self.dobry, self.opis = (sciezka, token, powieksz), None, 0.0, None, 0.0, ""

    def mow(self, opis):
        if opis != self.opis:
            print(opis, flush=True)
            self.opis = opis

    def daj(self):
        teraz = time.monotonic()
        try:
            if self.p and (teraz - self.od > 12 * 3600 or teraz - max(self.dobry, self.od) > 120):
                self.p.zamknij()    # co 12 h albo po 2 min bez obrazu zaczynamy od nowa
                self.p = None
            if self.p is None:
                if teraz < self.od + 30 and self.od:
                    return self.zapas(teraz)
                self.od = teraz
                self.p = Pulpit(*self.arg)
            e = self.p.etap()
            if e == "gotowe":
                panele = self.nastepny_panel(teraz)
                im = self.p.obraz()
                if len(panele) > 1:
                    kropki(im, panele.index(self.panel), len(panele))
                teraz = time.monotonic()
                if self.ostatni is not None or teraz - self.od > 5:
                    self.ostatni, self.dobry = im, teraz
                    self.mow("Pokazuje pulpit Home Assistanta")
            elif teraz - max(self.dobry, self.od) > 60:
                self.mow(f"Brak pulpitu: {self.OPISY.get(e, e)}")
        except Exception as e:
            self.mow(f"Blad przegladarki: {e}")
            if self.p:
                self.p.zamknij()
                self.p = None
        return self.zapas(teraz)

    def nastepny_panel(self, teraz):
        """Co self.zmiana sekund przechodzi do kolejnej zakladki pulpitu."""
        if self.zmiana <= 0:
            return []
        panele = self.p.panele()
        if not panele:
            return []
        if self.panel in panele and (len(panele) == 1 or teraz - self.od_panelu < self.zmiana):
            return panele
        nr = (panele.index(self.panel) + 1) % len(panele) if self.panel in panele else 0
        self.panel = panele[nr]
        self.p.przejdz(self.pulpit, self.panel)
        time.sleep(3)           # karty i wykresy musza sie narysowac
        self.od_panelu = time.monotonic()
        return panele

    def zapas(self, teraz):     # krotkie przerwy przykrywa ostatni obraz
        return self.ostatni if self.ostatni is not None and teraz - self.dobry < 90 else None


def petla_wifi(adres, token):
    sciezka = os.environ.get("RAMKA_PULPIT")
    pulpit = ObrazPulpitu(sciezka, token, float(os.environ.get("RAMKA_POWIEKSZENIE", "1.25")),
                          float(os.environ.get("RAMKA_ZMIANA") or 0)) if sciezka else None
    klucz, j, kiedy, opis, wysl = None, b"", 0.0, None, b""
    while True:
        dn, t = dane, time.localtime()
        im = pulpit.daj() if pulpit else None
        if im is not None:
            j, klucz = jpeg(im), None
        else:
            k = (t.tm_yday, t.tm_hour, t.tm_min, id(dn))
            if k != klucz:
                j, klucz = jpeg(rysuj(dn, t)), k
        if j != wysl or time.monotonic() - kiedy >= 30:
            try:
                st = wyslij_wifi(adres, j)
                nowy = "ESP32 odebral obraz, " + ("ramka podlaczona" if st["ramka"] else "ale NIE widzi ramki na USB")
                kiedy, wysl = time.monotonic(), j
                Path(OK_FILE).touch()
            except Exception as e:
                nowy = f"Brak polaczenia z ESP32: {e}"
                time.sleep(4)
            if nowy != opis:
                print(nowy, flush=True)
                opis = nowy
        time.sleep(3 if pulpit else 1)


def main():
    if "--podglad" in sys.argv:
        rysuj(dane, time.localtime()).save(sys.argv[-1])
        return
    with open(os.path.join(os.environ["CREDENTIALS_DIRECTORY"], "token")) as f:
        token = f.read().strip()
    threading.Thread(target=czytaj_ha, args=(token,), daemon=True).start()
    if os.environ.get("RAMKA_ESP"):
        petla_wifi(os.environ["RAMKA_ESP"].rstrip("/"), token)
    import usb.core, usb.util
    dev, klucz, p, od, ile, szukam = None, None, b"", 0.0, 0, False
    while True:
        dn, t = dane, time.localtime()
        k = (t.tm_yday, t.tm_hour, t.tm_min, id(dn))
        if k != klucz:
            p, klucz = pakiet(jpeg(rysuj(dn, t))), k
        try:
            if dev is None:
                dev = polacz()
                od, ile = time.monotonic(), 0
                if dev is None and not szukam:
                    print("Nie widze ramki na USB, czekam", flush=True)
                szukam = dev is None
            if dev is not None:
                wyslij(dev, p)
                ile += 1
                if ile == 1:
                    Path(OK_FILE).touch()
        except usb.core.USBError as e:
            print(f"LINK LOST po {time.monotonic() - od:.1f} s, wyslano {ile} obrazow: {e}", flush=True)
            if dev is not None:
                try:
                    if e.errno != 19:
                        dev.reset()
                except usb.core.USBError:
                    pass
                usb.util.dispose_resources(dev)
            dev = None
        time.sleep(POWTORZ)


if __name__ == "__main__":
    main()
