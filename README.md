# PSIR 2025Z - Distributed L-System Renderer

Projekt realizuje system rozproszonego renderowania fraktali L-Systemu przy użyciu protokołu UDP (ALP - Arduino L-system Protocol). 
System dzieli przestrzeń roboczą na strefy obsługiwane przez niezależne węzły obliczeniowe.

## Architektura Systemu
* **Serwer (C/Linux):** Zarządza podziałem przestrzeni (strefy X), przydziela zadania (JOB), obsługuje mechanizm przekazywania żółwia (Handover) oraz wyświetla wynik końcowy (ASCII Art).
* **Węzły (Arduino/Emulator):** Rozwijają instrukcje L-Systemu, wykonują obliczenia geometryczne i przesyłają dane o narysowanych punktach (DATA).
* **Protokół ALP:** Binarny protokół komunikacyjny z nagłówkiem (magic number, typ, ID klienta, długość payloadu).

## Funkcje Diagnostyczne
Serwer gromadzi statystyki sesji wyświetlane po zakończeniu rysowania:
* Liczba wysłanych i odebranych pakietów.
* Całkowity transfer danych (w bajtach).
* Średnia wielkość pakietu.

## Instrukcja uruchomienia

### Kompilacja Serwera
W folderze `server/` należy wykonać komendę:
```bash
make
