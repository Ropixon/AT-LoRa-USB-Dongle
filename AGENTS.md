# AT LoRa Dongle – pokyny pro Codex

## Účel a rozsah

Tento repozitář obsahuje firmware USB LoRa donglu se STM32L071, rádiem SX1262 a FreeRTOS. Přes sériové AT příkazy poskytuje přenos RAW LoRa paketů a ovládání rádia a AUX pinů. Síťovou logiku RopixNet řeší host; nepřidávej ji do donglu bez zadání.

V pracovním stromu RopixNet platí také nadřazené pokyny v `../../../AGENTS.md`.

## Orientace v projektu

- `Modules/ATInterface/` – parser AT příkazů a sériový port.
- `Modules/Tasks/MainTask/` – systémové příkazy a AUX logika.
- `Modules/Tasks/RFTask/` a `Modules/RF/` – rádiová úloha, konfigurace a ovladač SX1262.
- `Modules/NVMA/` – trvalé nastavení v paměti MCU.
- `Core/` – inicializace MCU a aplikační části; při změnách generovaného kódu zachovávej bloky `USER CODE`.
- `Drivers/`, `Middlewares/` a knihovna SX1262 – dodané knihovny; měň je jen v rozsahu potřebném pro úkol.
- `Core/Inc/hw_config.h` a `Core/Inc/hw_boards/` – výběr hardwaru a pinové mapy revizí desky.
- `README.md` a `AT_LORA_DONGLE_MANUAL*.md` – uživatelské rozhraní a příklady; změny veřejného chování promítni do příslušné dokumentace a `CHANGELOG.md`.

Výrobní podklady revize 2 jsou v sousedním `../HW/REV2_0/`, mimo tento Git repozitář. Jejich přítomnost neznamená podporu této revize firmwarem: aktuální CMake konfigurace zná `HW_BOARD_REV=0_0` a `1_0`. Adresář `Hardware/` uvnitř repozitáře obsahuje jiné, již existující podklady.

## Sestavení a ověření

Používej CMake alespoň 3.22, Ninja a nástroje `arm-none-eabi-*` dostupné v `PATH`. Příkazy spouštěj z kořene tohoto repozitáře. Platné varianty ověř v `CMakePresets.json` a `CMakeLists.txt`; příklady v `BUILD_INSTRUCTIONS.md` a pomocných build skriptech mohou být zastaralé.

```sh
cmake --list-presets
cmake --preset 868-xtal-v1-debug
cmake --build --preset 868-xtal-v1-debug
```

Příklad vybírá 868 MHz, XTAL a revizi desky 1.0; pro jinou desku zvol odpovídající preset. Po přesunu repozitáře nepoužívej starou CMake cache s absolutními cestami. Konfiguruj do nového prázdného výstupního adresáře pomocí `cmake --preset <preset> -B <adresář>` a sestav přes `cmake --build <adresář>`. Generované cache a výstupy ručně neopravuj ani je nepřidávej do commitů. Některé starší generované soubory jsou již sledované Gitem; jejich úklid dělej jen v rámci odpovídajícího úkolu.

Projekt nyní nemá v CMake definovanou automatickou testovací sadu. Skripty `rf_range_test.py`, `rf_tx_periodic.py` a příklady mohou komunikovat s hardwarem, vysílat a měnit nastavení. Spouštěj je jen v rámci výslovně zadaného hardwarového ověření. Ve výsledku rozliš, co se přeložilo, co prošlo softwarovými testy a co bylo ověřeno na desce.

## Pravidla změn

- Drž se zadání, zachovej cizí rozpracované změny a upřednostňuj jednoduchý čitelný kód. V C/C++ používej styl Allman.
- Zachovej kompatibilitu AT syntaxe, odpovědí a asynchronních událostí, zejména `+RX:`, `+TX:DONE`, `+TX:BUSY`, `+CAD:` a `+RADIO:ERROR`. Capability token `HOST_V1` používá host driver; seznam capabilities nezaměňuj za pevný řetězec.
- Změny pinových map a nastavení rádia vázej na konkrétní HW variantu a revizi. Zachovej funkčnost starších podporovaných desek.
- Flashování, mazání paměti, změny option bytes a spouštění debug konfigurací prováděj pouze na výslovný pokyn. J-Link konfigurace v `.vscode/launch.json` při restartu obsahuje příkaz `monitor erase 0x08008000, 0x400`.
- Před commitem ověř autorovu identitu a obsah změn. Cizí změny necommituj; push prováděj pouze na výslovný pokyn uživatele.
