# AT LoRa Dongle pro nRF54L05 a Zephyr

Samostatný cíl pro desku Ropixon s nRF54L05-QFAA-R a SX1262. STM32 projekt
zůstává v kořeni repozitáře a sestavuje se původními CMake presety.
AT syntaxi, odpovědi a rádiovou logiku přebírá port ze společných zdrojů.
Úplný popis příkazů zůstává v [českém manuálu](../../AT_LORA_DONGLE_MANUAL.md).

**Stav: implementovaný port čeká na ověření skutečné desky.** Překlad
nepotvrzuje zapojení, komunikaci s PC ani interoperabilitu rádia.

## Výchozí projekt a rozdělení práce

Původní vstupní bod je `Core/Src/main.c`. Inicializuje STM32 periferie a
spustí FreeRTOS prostřednictvím `Core/Src/freertos.c`. Aplikace má dvě hlavní
úlohy a dvě FIFO fronty, každou pro 16 zpráv `dataQueue_t`:

| Část | Odpovědnost a vlastnictví |
|---|---|
| `TaskMain`, `StartTaskCore()`, `main_task()` | AT handlery, systémové příkazy, formátování odpovědí a RF událostí; vlastní `main_ctx_t`. |
| `TaskRF`, `StartTaskRF()`, `radio_task()` | Inicializace a veškeré SPI operace SX1262, RX/TX/CAD/LBT a jeho časování; vlastní `radio_context_t`. |
| `queueMain` | Příkazy z AT parseru a zprávy rádia směřující do Main tasku. |
| `queueRadio` | Příkazy z Main tasku, oznámení DIO1 a časovačů směřující do RF tasku. |
| `NVMA` | Trvalá konfigurace; přístupy chrání mutex. |

TX handler alokuje `packet_info_t` i payload a předá vlastnictví RF tasku.
Při běžném TX se payload uvolní po zápisu do rádia a obal po obsluze zprávy.
LBT přebírá obojí až do TX nebo zrušení. Přijatý payload vlastní nejprve RF
task, po předání do Main tasku jej uvolňuje Main. DIO1 ISR pouze vloží
`CMD_RF_IRQ_FIRED`; čtení a mazání RF IRQ patří nadále RF tasku.
Po dokončení TX se nejprve obnoví RX a potom se předá událost `+TX:DONE`.

Dongle přenáší RAW LoRa pakety. Síťovou logiku RopixNetu řeší host;
v referenčním firmwaru není síťový automat, který by bylo třeba přenášet.

Společně se překládají zejména:

- `Modules/ATInterface/AT_cmd.c`: tabulka příkazů, parser, jednoduché systémové handlery.
- `Modules/Tasks/MainTask/Main_task.c` a `general_sys_cmd.c`: validace, handlery a odpovědi.
- `Modules/Tasks/RFTask/RF_Task.c` a `Modules/RF/Src/radio_user.c`: původní úloha a RF automaty.
- Semtech `sx126x.c`, `ral_sx126x.c`, `ralf_sx126x.c` a související přenositelné zdroje.
- `Core/Src/Constrain.c` a společné definice v `Core/Inc/app_common.h`.

Platformní soubory v tomto adresáři nahrazují STM32 startup, sériový transport,
GPIO/SPI HAL, logování, EEPROM a RTOS. Hlavičky `FreeRTOS.h`, `task.h`,
`queue.h`, `semphr.h`, `timers.h` a `cmsis_os*.h` jsou úzké adaptéry používaných
aplikačních API nad Zephyrem. **FreeRTOS kernel není součástí tohoto cíle.**

`TaskMain` a `TaskRF` mají stejnou prioritu 5 a střídání po 1 ms. Vyšší
prioritu 1 má `TimerService`, který sériově zpracovává časové události a
frontu 20 příkazů časovačů. Callbacky proto běží ve vlákně a mohou předávat
zprávy; neběží v ISR `k_timer`. `SerialWorker` s prioritou 6 odděluje parser
od UART callbacků a dovoluje předchozímu Main příkazu dokončit obsluhu.

## Hardware a Devicetree

Definice desky je v `boards/ropixon/at_lora_dongle/`, vlastní bindingy v
`dts/bindings/`. Cíl je `at_lora_dongle/nrf54l05/cpuapp`. Aplikační CPU
používá 96 KiB SRAM a 500 KiB RRAM; FLPR firmware se nesestavuje. Zdroj
nízkofrekvenčního taktu je interní RC, protože P1.00/P1.01 používá AT UART.

| Signál | GPIO | Použití |
|---|---|---|
| TX / RX | P1.00 / P1.01 | `uart20`, AT, výchozí 230400 baud, 8N1, bez HW flow control |
| TXD_LOG / RX_LOG | P0.00 / P0.01 | `uart30`, diagnostika, 115200 baud, 8N1 |
| LED_B / LED_R | P1.04 / P1.06 | LED z Devicetree; P1.05 (LED_G na STM32 desce) není osazená ani použitá |
| SX1262_DIO1 | P1.07 | Hrana do aktivní úrovně, oznámení RF tasku |
| SX1262_RESET | P2.00 | Aktivní LOW |
| SX1262_SCK | P2.01 | `spi00`, mode 0, 4 MHz |
| SX1262_MOSI | P2.02 | `spi00`, MSB first, 8 bitů |
| SX1262_MISO | P2.04 | `spi00` |
| SX1262_NSS | P2.05 | GPIO CS, aktivní LOW |
| SX1262_BUSY | P2.06 | Aktivní HIGH, čtení pollingem |
| RF_SW | P2.08 | Pin 3 `SW` modulu Dorji; trvale HIGH jako v původním ovladači |

Trasa SPIM00 odpovídá vyhrazeným funkcím QFAA pouzdra: P2.01 SCK,
P2.02 SDO, P2.04 SDI, P2.05 CSN. P2 nemá GPIO přerušení; BUSY je proto
čten pollingem a DIO1 zůstává na P1.07. Viz
[Nordic: QFN48 pin assignments](https://docs.nordicsemi.com/r/bundle/ps_nrf54l15/page/chapters/pin.html-qfn48).

SPI transakce drží NSS aktivní přes celý příkaz i data. Čekání BUSY má limit
100 ms, první 1 ms aktivně čeká a potom uvolňuje CPU po 1 ms. Reset zachovává
původní fyzické úrovně HIGH 5 ms, LOW 5 ms, HIGH 5 ms. Wakeup stáhne NSS,
počká na připravenost a vrátí NSS do neaktivní úrovně. Chyby SPI/GPIO/BUSY
se vracejí Semtech ovladači. Neúspěšná inicializace ponechá AT rozhraní
v provozu a ohlásí `+RADIO:ERROR`.
Po `SetSleep` je dodrženo nejméně 500 µs pro uložení kontextu rádia před
dalším probuzením.

Revize 2 má osazené jen dvě LED: červená značí příjem AT příkazu, modrá
vysílání nebo příjem LoRa. Zelená s heartbeatem STM32 desky chybí. Po startu
proto modrá třikrát blikne, jakmile se úspěšně inicializuje rádio; pokud
neblikne, rádio nebo firmware nenaběhly. Časovač zelené LED se pro tuto desku
nevytváří (`HW_HAS_GREEN_LED 0`).

### Napájení a hodiny

Mezi DCC a DECD je osazená tlumivka L1 (4,7 µH), proto DTS desky přepíná
VREGMAIN po startu z LDO na DC/DC, jak Nordic vyžaduje pro provoz.

32MHz krystal X1 není osazený a firmware z něj neběží. CPU a periferie běží
z interního HFINT, LFCLK z LFRC. Kalibrace LFRC je vypnutá
(`CONFIG_CLOCK_CONTROL_NRF_K32SRC_RC_CALIBRATION=n`), protože si pro ni Zephyr
spouští HFXO. Interní rádio nRF se nepoužívá. Přesnost AT UARTu proto závisí
jen na HFINT; při 230400 baud zatím testy prošly, dlouhodobě je vhodné ověřit
i chování za nízké a vysoké teploty.

### Potvrzené zapojení rádia a zbývající podklady

Dodaný výřez schématu identifikuje U5 jako Dorji DRF1262. Uživatel potvrdil,
že nyní osazuje variantu **T**. Varianty sestavení přesto zahrnují XTAL i TCXO,
stejně jako původní STM32 projekt. Samotné obecné označení ve schématu typ
oscilátoru neurčuje.

Ve výřezu je potvrzeno:

- `RF_SW` vede na pin 3 `SW`, napájení 3,3 V na pin 8 `VDD` a zem na piny
  2, 4, 5 a 7. Piny 6 a 9 nejsou externě připojené.
- NSS/SCK/MOSI/MISO vedou na piny 16/15/14/13; RESET/BUSY/DIO1 na 12/11/10.
  Označení sítí odpovídají dodané mapě GPIO.
- Nezapojený vnější DIO2 neznamená nepoužívaný DIO2 uvnitř modulu. Dorji
  uvádí jeho vnitřní připojení k RF přepínači; `dio2-as-rf-switch` proto
  zůstává zapnuté. Viz [DRF1262T, tabulka pinů](https://www.dorji.com/docs/data/DRF1262T.pdf).

RF_SW zůstává trvale HIGH, jak požaduje původní ovladač Dorji; přepínání
TX/RX řídí interní DIO2. Funkce `ru_radio_rfSwitch()` byla bez dynamického
přepínání již ve STM32 referenci. Elektrické průběhy a skutečný TX/RX ještě
nebyly změřeny na nové desce.

V `../HW/REV2_0/` jsou navíc BOM, osazovací plán a Gerbery; BOM potvrzuje
nRF54L05 a CH343P. Výřez rádia neukazuje zapojení USB–UART, LED ani AUX.
Červená a modrá LED na desce při testu blikaly; jejich klidový stav (polarita
aktivní HIGH v DTS) nebyl samostatně potvrzen.
Deska rev 2 nemá zapojené AUX piny, proto je firmware pro ni vůbec neobsahuje
(`HW_HAS_AUX_PINS 0` v `include/hw_config.h`). `AT+AUX`, `AT+AUX_PULSE` a
`AT+AUX_PULSE_STOP` odpovídají `ERROR - Unknown command`, chybí v `AT+HELP`
a capability tokeny `AUX` a `AUX_PWM_HW` se neinzerují. `auxPin_logic.c` se
na Zephyru nepřekládá. Starší PDF v `Hardware/`
patří STM32 desce.

## Připojení k PC a kompatibilita hosta

Původní firmware přijímá AT data na `USART1` prostřednictvím UART/DMA,
ne přes USB CDC implementované ve STM32. Původní deska používá CP2102;
BOM nové desky uvádí CH343P. PC tak v obou případech používá sériový port
externího USB–UART převodníku. Konečné propojení TX/RX, případné zapojení
DTR/RTS a chování při připojení musí potvrdit nové schéma a měření.

AT UART nemá konzoli ani log backend. Diagnostika jde výhradně na samostatný
LOG UART. Výchozí AT rychlost je 230400 baud, případně poslední uložená
hodnota; `AT+UART_BAUD=...` zachovává odeslání `OK`, prodlevu a restart.
Příkazy lze ukončit CR/LF; zůstává také podpora příkazů ukončených nečinností
linky. UART callbacky pouze sbírají data. Parser běží v `SerialWorker` a
aplikační RF handlery nadále v Main tasku.

Příkaz s CR/LF se předá ihned po přijetí jeho konce. Příkaz bez ukončení se
předá až po tichu na lince: 2 ms plus tři znaky při nastavené rychlosti. Když
DMA ohlásí plný 256B blok, linka tím ještě neutichla, a pracovník proto čeká
navíc dobu přenosu celého dalšího bloku. Dlouhý příkaz (např. 255 B v HEX) se
tak nikdy nevykoná po částech. Původní STM32 UART IDLE odpovídalo přibližně
délce jednoho znaku; pro spolehlivé rámování používat CRLF.

Ztráta přijatých bajtů (plný kruhový buffer, chybějící DMA blok, zastavený
příjem) se váže na místo v proudu dat. Řádky přijaté celé před ní se
vykonají; poškozený řádek se zahodí až po jeho CR/LF nebo po tichu na lince
a nevykoná se ani zčásti. Při chybě linky (framing error, overrun) se data,
která ovladač ohlásí po `UART_RX_STOPPED`, zahodí, protože chyba může ležet
uvnitř nich. Více ztrát se eviduje zvlášť
(fronta 8 míst); když se fronta zaplní, zahodí se vše až po nejnovější ztrátu.

Odpovědi se ukládají do 4KiB kruhového bufferu a odesílají asynchronně přes
DMA po nejvýš 256 B. Zápis tedy neblokuje úlohu po dobu přenosu, ani u
`AT+HELP` při 9600 baud. Odpověď složená z více zápisů (`AT+IDENTIFY`,
`AT+HELP`, `AT+LR_TX_SET?`, odpovědi Main tasku) se nejdřív sestaví a do
bufferu vloží celá, nebo vůbec: na zámek a volné místo čeká nejvýš 1 s, pak se
zahodí celá a počet zahozených bajtů se zapíše do logu. Host tak nedostane
useknutý řádek bez CRLF a odpovědi se nepromíchají. Výjimkou je selhání
spuštění DMA přenosu, kdy se zahodí jeho část (nejvýš 256 B) a pokračuje se
další. Zahozený může být i asynchronní řádek (`+TX:DONE`, `+RX:`), host proto
má mít vlastní timeout. Před restartem (`AT+SYS_RESTART`, `AT+FACTORY_RST`,
`AT+UART_BAUD=`) firmware čeká, až se odešle buffer i běžící přenos; limit
odpovídá množství dat při aktuální rychlosti plus 100 ms (plný buffer při
9600 baud asi 4,4 s) a watchdog se mezitím krmí.

Zachované asynchronní řádky zahrnují `+RX:`, `+TX:DONE`, `+TX:BUSY`,
`+CAD:FREE`, `+CAD:BUSY`, `+CAD:ERROR` a `+RADIO:ERROR`, včetně CRLF.
`AT+CAPS` stále obsahuje `HOST_V1`; host má ověřovat jednotlivé tokeny,
ne přesnou shodu celého seznamu. `AT+IDENTIFY` zachovává 24 hex číslic UID:
64bitové Nordic device ID je doplněno nulovým třetím slovem.

Host používající ručně zvolený COM port a AT identifikaci nepotřebuje
firmwarové USB VID/PID. Filtr na CP2102, jeho popis nebo VID/PID však novou
CH343P desku nemusí najít. `rf_range_test.py` vyhledává CP210x (`10C4:EA60`)
i CH343P (`1A86:55D3`) a test AUX přeskočí, pokud firmware nehlásí
capability `AUX`. Celý test na nové desce zatím spuštěn nebyl. Při zkoušce existujícího host driveru ověřit
také otevření s `dtr=False`, `rts=False`, odpojení/připojení USB a opětovné
vyhledání portu.

## Trvalá konfigurace

STM32 `Modules/NVMA/NVMA.c` ukládá jednotlivé hodnoty do datové EEPROM.
Zephyr implementace `src/NVMA.c` zachovává veřejné funkce `NVMA_*` a
ukládá konfiguraci jako verzovaný NVS záznam s CRC a kontrolním čtením.
Výchozí konfigurace i factory reset zapisují celý nový záznam.

NVS oddíl zabírá `0x79000` až `0x7CFFF`, tedy 16 KiB. Obraz aplikace má
prostor `0x00000` až `0x78FFF`. Inicializace a případný první zápis NVMA
proběhnou před spuštěním obou aplikačních úloh, aby RF task vždy načetl
platné hodnoty. Potom se spustí watchdog s limitem 2500 ms. Heartbeat běží
každou sekundu: Main task po jeho přijetí požádá RF task o odpověď a watchdog
nakrmí až po ní. Ztracená zpráva v plné frontě tak vynechá jen jeden cyklus. Konfigurace STM32 EEPROM
se na nový čip automaticky nemigruje.

Rozložení určuje DTS desky; `sysbuild.conf` proto vypíná Partition Manager,
který by jinak NVS přesunul na `0x77000` a zvětšil na 24 KiB. Tabulka paměti
při buildu ukazuje oblast jako řádek `EEPROM`. Jde jen o zobrazení, obsazení
je vždy 0 %; firmware k datům přistupuje přes `storage_partition`.

Když nejde NVS připojit nebo záznam přečíst (poškozený obsah, neznámá verze),
start se nezastaví. Dongle poběží na výchozích hodnotách v režimu jen pro
čtení a uložený záznam nepřepíše. AT odpovídá na dotazy, RX funguje; změny
nastavení a vysílání odmítne hláškou
`ERROR: Stored configuration unreadable, use AT+FACTORY_RST`. Až
`AT+FACTORY_RST` zapíše nový záznam s výchozími hodnotami. Pokud nejde NVS
vůbec připojit (poškozený oddíl nebo paměť), `AT+FACTORY_RST` selže také a
dongle zůstane jen pro čtení; pomůže až nové nahrání s mazáním oddílu.
Diagnostika jde na LOG UART.

Verze záznamu 2 přidává na konec rozložení verze 1 volbu modemu pro TX a RX
a GFSK nastavení obou směrů. Záznam verze 1 (poznaný podle délky a čísla
verze) se při startu převede: hodnoty verze 1 zůstanou, nová pole dostanou
výchozí hodnoty a převedený záznam se hned zapíše. Když zápis selže, záznam
verze 1 zůstane beze změny a dongle běží jen pro čtení na výchozích
hodnotách. Firmware bez GFSK záznam verze 2 nepřečte (jiná délka) a přejde
do režimu jen pro čtení, dokud `AT+FACTORY_RST` nezapíše záznam jeho verze.

Selhání zápisu za běhu vede k fatální chybě; původní veřejné settery vracejí
`void`, proto port nesmí potvrdit neuložené nastavení odpovědí `OK`. Celá TX
nebo RX konfigurace z `AT+LR_TX_SET` / `AT+LR_RX_SET` / `AT+FSK_TX_SET` /
`AT+FSK_RX_SET` a uložený paket (délka i data) se zapisují jedním NVS
záznamem.

### GFSK

Zephyr cíl zapíná `HW_HAS_GFSK`; STM32 ho má vypnutý a GFSK kód se pro něj
nepřekládá. TX a RX mají vlastní modem, protože firmware před každým
vysíláním i spuštěním příjmu nahraje do SX1262 celou konfiguraci daného
směru. Po vysílání se tak rádio vrátí do RX modemu. Adresu uzlu a broadcastu
zapisuje `radio_user.c` přímo do registrů `0x06CD` a `0x06CE`, protože
dodaný ovladač pro ně funkci nemá. Detektor preambule se odvozuje z délky
preambule. CAD a LBT jsou jen pro LoRa: AT vrstva je s GFSK TX modemem
odmítne a rádiová vrstva ukončí čekající LBT paket `+TX:BUSY`, pokud se TX
modem přepne během CAD nebo backoffu, i s `force=1`. Paket tak nikdy
neodejde jinou modulací, než pro kterou byl kanál ověřen. Uživatelský popis je v manuálech.

Výchozí RF hodnoty vycházejí z `NVMA.h`: SF9, BW index 7 (125 kHz), CR45,
TX výkon 22 dBm, normální IQ v obou směrech, explicitní hlavička, CRC zapnuté,
preambule 12, LDRO auto, sync word `0x12`, HEX RX výstup a RX forwarding
zapnutý. Perioda uloženého TX paketu je 1000 ms.

Volba `HW_VARIANT` mění výchozí frekvenci pro nové úložiště nebo factory
reset, stejně jako ve STM32 projektu. Již uložená frekvence zůstává v NVS
zachována i po přehrání jiného buildu; skutečné hodnoty lze přečíst AT dotazy.
Volba XTAL/TCXO je naopak vlastnost sestavení a z NVS se nenačítá.

## Sestavení

Cílový workspace při portování: **nRF Connect SDK 3.1.1**, Zephyr **4.1.99**,
Zephyr SDK/toolchain **0.17**. Použít NCS shell s odpovídajícím Pythonem,
CMake alespoň 3.20, Ninja, `west`, `ZEPHYR_BASE` a Zephyr toolchainem. Ve zdejším systému
je SDK v `C:/ncs/v3.1.1`. Níže uvedené příkazy se spouštějí z kořene FW.

Nový cíl přijímá stejnou CMake volbu `HW_VARIANT` jako STM32. Výchozí je
`915_TCXO`, stejně jako v kořenovém STM32 CMake; každá varianta se promítá
do Devicetree přes samostatný overlay v
`boards/ropixon/at_lora_dongle/variants/`:

| `HW_VARIANT` | Výchozí TX/RX frekvence | Oscilátor a řízení DIO3 |
|---|---|---|
| `868_XTAL` | 869525000 Hz | DRF1262G, XTAL, DIO3 TCXO vypnuté |
| `868_TCXO` | 869525000 Hz | DRF1262T, TCXO 1,8 V, prodleva 5 ms |
| `915_XTAL` | 923300000 Hz | DRF1262G, XTAL, DIO3 TCXO vypnuté |
| `915_TCXO` | 923300000 Hz | DRF1262T, TCXO 1,8 V, prodleva 5 ms |

DRF1262G používá krystal, DRF1262T TCXO; rozlišení potvrzuje
[dokumentace Dorji](https://dorji.com/info-detail.php?InfoId=30).
Napětí 1,8 V pro nové TCXO varianty vychází z parametru `VTCXO` v
[DRF1262T Rev. 1.20, tabulka 2](https://www.dorji.com/docs/data/DRF1262T.pdf).
Jde o napájení oscilátoru přes DIO3, nikoli napájení celého modulu, které je
ve schématu 3,3 V. Původní STM32 TCXO konfigurace 3,0 V se nemění. Jiná
revize modulu s odlišným oscilátorem musí dostat odpovídající board overlay;
uživatelský `EXTRA_DTC_OVERLAY_FILE` se aplikuje po overlayi varianty.

```powershell
west build -b at_lora_dongle/nrf54l05/cpuapp ports/zephyr -d build/nrf54l05-868-tcxo -- -DHW_VARIANT=868_TCXO "-DBOARD_ROOT=$PWD/ports/zephyr"
```

Ekvivalentní přímé CMake sestavení ve stejném SDK prostředí:

```powershell
cmake -S ports/zephyr -B build/nrf54l05-868-tcxo -G Ninja -DBOARD=at_lora_dongle/nrf54l05/cpuapp -DHW_VARIANT=868_TCXO
cmake --build build/nrf54l05-868-tcxo
```

Pro jinou variantu změnit `HW_VARIANT` a použít samostatný build adresář,
například `-DHW_VARIANT=915_XTAL` a `build/nrf54l05-915-xtal`. AT identifikace
přebírá údaj o pásmu i oscilátoru z výsledného Devicetree.

Všechny čtyři varianty jsou také v `ports/zephyr/CMakePresets.json`. V nRF Connect
pro VS Code zvolit u aplikace **Add build configuration** a v poli CMake preset
například `nRF54L05 v2.0 - 868 MHz TCXO`. Výstup je v `ports/zephyr/build/v2-868-tcxo`.

Konkrétní ověřené prostředí ve Windows používá CMake 3.28.1 ze STM32CubeCLT,
Python a Zephyr SDK 0.17.0 z toolchainu `c1a76fddb2` (GCC 12.2.0). Jeho
vlastní `opt/bin/cmake.exe` (3.21) pro tento cíl stačí; CMake 3.22+ vyžaduje jen STM32 build.
Příklad nastavení pro toto pracoviště:

```powershell
$env:PATH = 'C:\ST\STM32CubeCLT_1.18.0\CMake\bin;C:\ncs\toolchains\c1a76fddb2\opt\bin;C:\ncs\toolchains\c1a76fddb2\opt\bin\Scripts;' + $env:PATH
$env:ZEPHYR_BASE = 'C:\ncs\v3.1.1\zephyr'
$env:ZEPHYR_TOOLCHAIN_VARIANT = 'zephyr'
$env:ZEPHYR_SDK_INSTALL_DIR = 'C:\ncs\toolchains\c1a76fddb2\opt\zephyr-sdk'
cmake -S ports/zephyr -B build/nrf54l05-868-tcxo -G Ninja -DBOARD=at_lora_dongle/nrf54l05/cpuapp -DHW_VARIANT=868_TCXO "-DUSER_CACHE_DIR=$PWD/build/zephyr-cache"
cmake --build build/nrf54l05-868-tcxo
```

Po změně umístění repozitáře nebo SDK zvolit nový prázdný build adresář.
Soubory vygenerované v `build/` neupravovat ručně. Výstupy jsou v jeho
podadresáři `zephyr/`, zejména `zephyr.elf` a `zephyr.hex`.

STM32 se nadále sestavuje samostatně:

```powershell
cmake --preset 868-xtal-v1-debug -B build/stm32-port-check
cmake --build build/stm32-port-check
```

## Flashnutí

Po kontrole schématu, připojení SWD a výslovném zadání flashování použít
v NCS shellu z kořene FW:

```powershell
west flash -d build/nrf54l05-868-tcxo --runner nrfutil
```

Je potřeba kompatibilní SWD probe a nainstalovaný Nordic `nrfutil` runner.
Definice desky také obsahuje J-Link zařízení `nRF54L05_M33`, rychlost 4000 kHz:

```powershell
west flash -d build/nrf54l05-868-tcxo --runner jlink
```

Skutečný probe, jeho podpora cílového čipu a funkce runneru nebyly na desce
ověřeny. Příkazy jsou návod; v rámci portování nebyly spuštěny. Úplné smazání
paměti odstraní také NVS konfiguraci.

## Provedené a čekající ověření

| Kontrola | Výsledek |
|---|---|
| STM32 build `868-xtal-v1-debug` (čistá složka) | PASS; RAM 19432 B, flash 123512 B, bez varování |
| STM32 build `915-tcxo-v0-debug` (čistá složka) | PASS; RAM 19432 B, flash 123356 B, bez varování |
| nRF54L05 všechny čtyři `HW_VARIANT` (čistý build) | PASS; flash 144504 B, RAM 66184 B, bez varování |
| Výsledné Devicetree všech čtyř variant | PASS; 869525000 / 923300000 Hz, XTAL / TCXO 1,8 V, VREGMAIN DC/DC |
| Kalibrace LFRC | PASS v `.config`; `CONFIG_CLOCK_CONTROL_NRF_K32SRC_RC_CALIBRATION` není nastaveno |
| Neplatná volba `HW_VARIANT` | PASS; konfigurace ji odmítne s konkrétní chybou |
| Hranice aplikačního obrazu vůči NVS | PASS; `CONFIG_USE_DT_CODE_PARTITION=y`, `CONFIG_FLASH_LOAD_SIZE=0x79000` |
| [Regresní test AT parseru](tests/at/README.md) | NEVYKONÁNO, není dostupný nativní C překladač |
| [8 testů RTOS nad Zephyrem](tests/rtos/README.md) | NEVYKONÁNO, `QEMU-NOTFOUND` |
| Flash a start desky rev 2 (build z 20. 12. 2026) | PASS; J-Link, modrá LED 3× po startu |
| AT přes CH343P | PASS; `AT+IDENTIFY`, `AT+CAPS` bez `AUX`, AUX příkazy `ERROR - Unknown command` |
| TX/RX se STM32 donglem v0.0, CAD a LBT (build z 20. 12. 2026) | PASS; `rf_range_test.py` 32/32 oběma směry, LBT 14/14 |
| Úpravy z revizí 21. 12. 2026 (UART, TX_DONE, obnova rádia, LBT, DC/DC, NVS) na desce | NESPUŠTĚNO |
| Obnova nastavení po restartu a výpadku napájení | NESPUŠTĚNO |
| USB hotplug, DTR/RTS a opětovné připojení | NESPUŠTĚNO |
| GFSK (větev `feat/zephyr-gfsk`): build `v2-868-tcxo` a STM32 `868-xtal-v1-debug` | PASS; nRF flash 150504 B, RAM 66280 B; STM32 flash 123468 B; bez varování |
| GFSK na desce (build 8b59230): převod NVS z verze 1, AT příkazy bez vysílání | PASS; 60/60 kontrol, nastavení LoRa i uložený paket po převodu shodné, validace a jedna odpověď `ERROR`, TOA/TSYM v GFSK, CAD/LBT odmítnuto, RX v GFSK bez `+RADIO:ERROR`, uložení přes restart |
| GFSK TX/RX s protistranou, adresní filtr, pevná délka, změna modemu během LBT | NESPUŠTĚNO |

Výsledky sestavení nepředstavují vykonání regresních testů. Řádky PASS na
desce platí pro uvedený build, ne pro pozdější úpravy.

Plán ověření po potvrzení schématu a zpřístupnění HW:

1. Zkontrolovat napájení, oscilátor rádia, polarity LED/RF_SW a SWD. Změřit
   RESET, NSS a BUSY při startu; log sledovat na samostatném LOG UART.
2. Otevřít COM stávajícím PC driverem, ověřit `AT`, `AT+IDENTIFY`, `AT+CAPS`,
   `AT+UART_BAUD?` a neznámý příkaz. Porovnat skutečné bajty včetně CRLF,
   chybových hlášení a pořadí odpovědí s STM32 referencí.
3. Ověřit dotazy, platné změny a odmítnutí chybných RF parametrů, včetně
   společných `AT+LR_TX_SET` a `AT+LR_RX_SET`. Číst zpět uložené hodnoty.
4. Se shodnými parametry protistrany ověřit oba směry RAW TX/RX a přesný
   payload, RSSI/SNR, `+TX:DONE`, CAD, LBT a přechod zpět do RX.
   Změřit DIO1 a řízení RF přepínače během obou směrů.
5. Uložit RF konfiguraci a paket, provést restart i odpojení napájení,
   ověřit načtení parametrů a uložený paket. Samostatně prověřit změnu baud
   rate s restartem a factory reset.
6. Vyzkoušet odpojení/připojení USB, otevření/zavření portu a DTR/RTS
   pomocí původního hosta. RF skripty spouštět až v rámci zadaného
   hardwarového ověření; mohou vysílat a měnit trvalé nastavení.

## Odchylky a názvy

Veřejné aplikační názvy, struktury, fronty i odpovědnosti Main/RF tasku
zůstávají zachované. Platformní `portSTM32` nahrazuje `portZephyr` a
EEPROM nahrazuje NVS. Nové `SerialWorker` a `TimerService` zajišťují
transport a časovače; nepřebírají RF automat ani Main handlery. Parser
byl přesunut z UART ISR do sériového vlákna, protože některé jeho
handlery čekají, zapisují konfiguraci nebo restartují MCU.

Rozdíly viditelné pro hosta jsou nový COM převodník, identita HW/UID a
chybějící AUX piny (capability `AUX`). Diagnostika je oddělena na LOG UART.
Kopie parametrů parseru je na Zephyru ohraničena skutečnou délkou řetězce
místo původní délky celého příkazu. `AT_cmd_t` zde není `packed`, protože
jde o vnitřní kontext s ukazateli, nikoli formát paketu; vyžaduje správné
zarovnání pro nativní API. Jména souborů a veřejných aplikačních funkcí se
nemění. Členy zpráv a identifikátory se přesunuly z `main.h` do společné
`app_common.h`, aby nezávisely na STM32 hlavičkách.
Zapojení rádiové části potvrzuje dodaný výřez schématu; elektrické průběhy se
neměřily. XTAL/TCXO se volí sestavením podle osazené varianty; klidová
polarita LED nadále čeká na měření. TX/RX se STM32 donglem prošly na desce
s buildem z 20. 12. 2026 (viz tabulka výše). Pozdější úpravy, obnova
konfigurace po restartu a výpadek napájení na desce ověřené nejsou.
