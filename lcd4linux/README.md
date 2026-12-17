# Sterownik LCD4Linux (wersja na kablu)

Poprawiony `drv_SamsungSPF.c`: wysyła `0x04`, powtarza obraz, łączy się ponownie po błędach
i zapisuje w logu czas połączenia (`LINK LOST`). Nowe opcje w sekcji `Display`:
`Resend` (ms, domyślnie 2000) i `StatusPoll` (0/1).

Plik pochodzi z projektu LCD4Linux i jest na licencji **GPL v2 lub nowszej** (patrz nagłówek).
Do reszty tego repozytorium nie jest potrzebny.
