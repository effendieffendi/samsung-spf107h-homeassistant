# Protokół Mini Monitor (SPF-107H)

| | |
|---|---|
| USB | `04e8:2035` pamięć masowa, `04e8:2036` Mini Monitor |
| Interfejs / endpoint | 0 / Bulk OUT `0x02` |
| Obraz | JPEG 1024×600 (nie progresywny) |

**Przełączenie 2035 → 2036:** GET_DESCRIPTOR `80 06`, wValue `0x00fe`, wIndex `0x00fe`, długość 254.
Ramka znika z USB i wraca jako `2036`.

**Po połączeniu** (vendor IN, `bmRequestType 0xC0`):

| bRequest | Długość | Uwagi |
|---|---|---|
| `0x04` | 1 | utrzymuje tryb Mini Monitor |
| `0x01` | 2 | odpowiedź `18 04`, czyli bajty 2–3 nagłówka; wysyłane też po każdym obrazie |
| `0x06` | 2 | status; tutaj nieużywany |

**Obraz:**

```
A5 5A 18 04 | długość LE32 = JPEG + 14 | 48 00 00 00 | JPEG | FF 00 | zera do 65536 B
```

Program powtarza obraz co 2 s. Inne projekty opisują limit czasu, po którym ramka bez
nowych obrazów wychodzi z trybu monitora. JPEG musi mieć najwyżej 65522 B, żeby zmieścić
się w jednym bloku 64 KB; większych nie sprawdzano.
