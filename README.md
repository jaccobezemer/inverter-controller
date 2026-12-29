# Inverter Controller (ESP-IDF)

Regelt en monitort een Growatt-omvormer op basis van P1-data en de Sessy-thuisaccu. Heette tot december
2026 P1-meterbrug.

Een ESP32 bij de omvormer doet zich op RS485 voor als Eastron SDM-kWh-meter op het
aansluitpunt. Het netto vermogen komt uit de slimme meter (P1) en wordt door de P1 Transmitter in de
meterkast aangeleverd: primair via de **CC1101-radio (434 MHz, versleuteld)**, met WiFi als
reserve (UDP of ESP-NOW). Zolang er radiopakketten binnenkomen heeft de radio **voorrang**; valt
hij weg, dan neemt WiFi het binnen 3 s over (zie "P1-data via de CC1101-radio").
De Growatt MIN 4200TL-XH2 regelt daarmee zelf naar 0 W teruglevering.
Er wordt niets naar de omvormer geschreven; die leest alleen de "meter" uit.

```
slimme meter --P1--> P1 Transmitter (meterkast) --CC1101 434 MHz (aan/uit)-------------> Inverter Controller (T-Display S3) --RS485--> Growatt XH2
                                                 --WiFi: UDP via mDNS óf ESP-NOW---------^
```

## Verbindingen kiezen (webpagina)

Op de webpagina (Instellingen) kies je; de standaard komt uit menuconfig (menu "Inverter Controller"):

- **"Radio (CC1101, 434 MHz)"**: aan of uit (vinkje). Pinnen en frequentie staan in `main/radio_config.h`.
- **"WiFi-route"**: precies één van (keuzerondjes)
  - **UDP**: het volledige DSMR-telegram, onversleuteld, naar de ontvangers die via mDNS gevonden
    worden. Andere ontvangers (bv. een zonneboiler-controller) kunnen dit ook gebruiken.
  - **ESP-NOW**: hetzelfde versleutelde pakket van 57 bytes als de radio (AES-128-CCM, zelfde
    sleutel), als broadcast. Er is geen router-verkeer, geen IP-adres en geen mDNS nodig.

Kies in de P1 Transmitter en de Inverter Controller **dezelfde** WiFi-route.

De radio heeft voorrang. Levert de radio 3 s niets, dan neemt de WiFi-route het over; zodra de
radio weer levert, heeft die weer voorrang.

Gaan radio en ESP-NOW allebei aan, dan verstuurt de zender elk pakket één keer versleuteld over
beide routes. De controller gebruikt het exemplaar dat het eerst binnenkomt en ziet het tweede als
dubbel (zelfde teller), niet als fout. "Gemist" telt alleen pakketten die op **geen enkele** route
binnenkwamen.

ESP-NOW-aandachtspunten:
- ESP-NOW zendt op het WiFi-kanaal van het accesspoint waarmee het apparaat verbonden is. Zender en
  controller moeten dus met **hetzelfde accesspoint** (of in elk geval hetzelfde kanaal) verbonden
  zijn. Bij een mesh met verschillende kanalen per accesspoint werkt het niet betrouwbaar.
- **Zonder WiFi** ("Zonder WiFi-verbinding (vast kanaal)", onder ESP-NOW): het apparaat verbindt met geen
  enkel accesspoint en ESP-NOW gebruikt het ingestelde kanaal (1-13). Zet dit **aan beide kanten**
  aan, met **hetzelfde kanaal**. Een mengvorm (één kant op WiFi, de andere op een vast kanaal) werkt
  alleen zolang de router op dat kanaal blijft, en veel routers wisselen automatisch van kanaal.
  Kies bij voorkeur een kanaal dat je router niet gebruikt.
  - Zonder WiFi heeft de controller geen IP-adres, mDNS of setup-portal. Het scherm toont
    "ESP-NOW kanaal N" in plaats van het IP-adres. De webpagina is dan bereikbaar via het
    onderhouds-AP: druk kort op de **BOOT-knop (GPIO0)**, het scherm toont dan "AP 192.168.4.1".
- In setup-modus (SoftAP) staat ESP-NOW uit; de radio werkt dan wel.
- Een broadcast heeft geen bevestiging en wordt niet herhaald. Er komt elke seconde een nieuw pakket
  en de data verloopt pas na 5 s, dus een enkel gemist pakket maakt niet uit.

Een wijziging op de webpagina geldt na de automatische herstart; er hoeft niets opnieuw gebouwd te
worden.

## Webpagina: status, instellingen en firmware-update (OTA)

Zodra de controller met WiFi verbonden is, staat er een webpagina op **http://inverter-controller.local** (of het
IP-adres, dat ook rechtsboven op het scherm staat). Drie tabbladen:

- **Status**: dezelfde gegevens als in de status-log, elke 2 s ververst.
- **Instellingen**: alle keuzes die geen pin zijn (route, radio, datasnelheid, kanaal, ...). "Opslaan
  en herstarten" bewaart ze in NVS en herstart; ongeldige waarden worden geweigerd en er wordt dan
  niets opgeslagen. Velden die bij de huidige keuze niet gelden, zijn verborgen.
  Onder Netwerk staat ook het blok WiFi-netwerk: zoeken en verbinden, dat werkt direct, zonder herstart.
- **Systeem**: firmware bijwerken, herstarten, en "Instellingen naar
  standaard".

**menuconfig levert alleen nog de standaardwaarden.** Wat op de webpagina is opgeslagen gaat voor;
een gewijzigde standaard in menuconfig heeft daarna geen effect meer op dat veld. "Instellingen naar
standaard" wist alle opgeslagen instellingen (de WiFi-gegevens blijven), zodat menuconfig weer geldt.
Pinnen staan alleen in menuconfig en `main/radio_config.h`.

**Firmware bijwerken:** bouw zoals altijd, kies op de webpagina onder Systeem het bestand
`build/inverter_controller.bin` en upload het. Het apparaat controleert eerst of het een firmware voor deze chip
en dit project is (een .bin van het andere project wordt geweigerd), schrijft hem in de andere
app-partitie en herstart. De nieuwe firmware draait daarna **60 s op proef**: loopt hij in die tijd
vast of herstart hij, dan start de bootloader weer de vorige versie. Na 60 s wordt hij definitief
(in de log: "definitief"). De pagina wacht tot het apparaat terug is en laadt zichzelf opnieuw.

**Zonder WiFi-verbinding** (ESP-NOW op een vast kanaal) is de webpagina bereikbaar via het
**onderhouds-AP**: een open netwerk met de hostnaam als naam, op het ESP-NOW-kanaal, adres
**http://192.168.4.1**; een telefoon opent de pagina vanzelf als "inlogpagina", net als bij het
setup-netwerk. ESP-NOW blijft daarbij gewoon werken. Het AP staat altijd aan of alleen
op verzoek (instelling "Onderhouds-AP altijd aan"); op verzoek: een korte druk op de BOOT-knop (GPIO0) zet het aan of uit. Het gaat na 30 minuten
vanzelf uit. Herstart je vanaf de webpagina (ook na een update), dan komt het AP na de herstart
eenmalig terug, zodat de pagina het apparaat terugvindt.

De pagina heeft geen wachtwoord: iedereen in je netwerk (of op het onderhouds-AP) kan instellingen
wijzigen en firmware uploaden. In setup-modus (`InverterController-Setup`) draait dezelfde pagina; hij opent dan op het WiFi-blok.

### Eenmalig via USB

De eerste keer na deze versie moet je **via USB** flashen (`idf.py flash`): de bootloader is
gewijzigd (terugvallen naar de vorige firmware) en de partitietabel ook: de oude ene app-partitie van 3 MB is vervangen door twee van 4 MB. NVS staat op dezelfde plek, dus WiFi-gegevens en de radioteller blijven bewaard. Daarna kan alles via de webpagina.
Dit is een volledige herbouw; de bestaande `sdkconfig` is al bijgewerkt.

## Status

- Getest op de pc: DSMR-parser (CRC, OBIS-waarden) en de Modbus-afhandeling (registermap,
  CRC, exceptions, verkeerd adres, verouderde data). Zie `test/test_core.c`.
- `main.c` is gecontroleerd tegen de headers van ESP-IDF v5.3.2 (syntaxis en types), maar
  **nog niet gebouwd of op hardware gedraaid**.
- Getest op een MIN 4200TL-XH2 (AL1.0, RJ45) met `tools/modbus_poll.py` en een USB-RS485-module,
  2026-12-26: de omvormer accepteert een nagebootste SDM 1-fase meter op adres 1, 9600 8N1. Hij
  vraagt elke 100 ms een van de blokken 0x0000 (14), 0x0012 (14), 0x0046 (10) en 0x0156 (4); die
  zitten allemaal in de firmware. Een antwoord binnen 1-2 ms accepteerde hij niet (waarschuwing
  401), na 20 ms wel; de firmware wacht daarom ook zo'n 20 ms (`REPLY_DELAY_MS`).
- De controller zelf werkt op poort Meter: 10 vragen per seconde, alle beantwoord, Pm op het display
  klopt met het verbruik en waarschuwing 401 verdwijnt (limiet op 100 %).
- Het uitlezen van de omvormer via de tweede RS485-module op poort SYN werkt ook, tegelijk met de meter.
- **Nog niet getest:** het teken bij teruglevering en het begrenzen (limiet onder 100 %).
  Registers die de omvormer vraagt en die niet in de map staan, komen in de log.

## Hardware

- LilyGO T-Display S3 (ESP32-S3R8, 16 MB flash, 8 MB PSRAM, 1,9" scherm 170x320; USB-C-voeding bij de omvormer)
- RS485-module met **MAX485CSA (5 V)**, 44,5 × 14 mm, met DE- en /RE-pinnen
  ([AliExpress 1005009455421711](https://nl.aliexpress.com/item/1005009455421711.html))
- Eigen print: schema en print (KiCad) staan in [`hardware/`](hardware/README.md)

| T-Display S3 | MAX485-module | Kconfig-optie     |
|--------------|---------------|-------------------|
| GPIO2        | DI            | `RS485_TX_GPIO`   |
| GPIO1        | RO, via deler 10k/20k | `RS485_RX_GPIO` |
| GPIO10       | DE + /RE, 680 Ω naar GND | `RS485_DE_GPIO` |
| 5V           | VCC           |                   |
| GND          | GND           |                   |

- De module draait op 5 V (uit de 5V-pin van de T-Display, dus van de USB-C). RO is dan een
  5V-signaal: een deler van 10 kΩ / 20 kΩ maakt er 3,3 V van voor GPIO1. DI en DE/RE krijgen
  3,3 V van de ESP; dat is genoeg voor de MAX485 (hoog ≥ 2 V).
- De module heeft zelf 10 kΩ-pull-ups naar VCC op RO, RE, DE en DI. De pull-down van 680 Ω op
  DE/RE houdt de zender daardoor toch uit tijdens het opstarten (een 10 kΩ pull-down kan dat
  niet tegen die pull-ups in).

Niet gebruiken voor RS485: GPIO4 (accuspanning), GPIO5-9 en 38-48 (scherm), GPIO15 (voeding scherm),
GPIO0/14 (knoppen).

GPIO43/44 (UART0) worden bewust niet gebruikt: daar komt bij het opstarten de bootloader-log op.

### Aansluiten op de Growatt MIN 4200TL-XH2

Er bestaan twee uitvoeringen van de XH2, elk met een eigen handleiding:
- **Met 16-polige SYS COM-poort** (ronde stekker met wartel): [handleiding EN 2024-12-17](https://nl.growatt.com/upload/file/MIN_2.5-6K_TL-XH2_User_Manual_EN.pdf).
- **Met zes RJ45-poorten** DRMS, COM, BAT, Meter, SYN en RS485: [handleiding RJ45 EN 2025-10-27](https://en.growatt.com/upload/file/MIN_2.5-6K_TL-XH2_User_Manual_RJ45_EN.pdf).
  Dit is de uitvoering hier (MIN 4200TL-XH2).

Growatt beveelt de **Eastron SDM120CT-M (40 mA)** aan, een 1-fase meter (§6.8). Op de controller
hoort daar "1-fase meter (SDM120/SDM230)" bij.

**RJ45-uitvoering: de controller gaat op de poort "Meter".** RJ45-handleiding, hoofdstuk 16
(aansluitschema's per meter, p. 59-60), voor zowel de SDM120CT-MA als de andere 1-fase meter:

| RJ45-pin poort Meter | Kleur (T568B) | Signaal | Klem op de RS485-module |
|---|---|---|---|
| 5 | wit-blauw | RS485A (+) | **A** |
| 4 | blauw | RS485B (−) | **B** |

Volgorde van de poorten volgens de handleiding: DRMS-COM, BAT-Meter, SYN-RS485. Op poort Meter toont
`python tools/modbus_poll.py COM5 --mode listen` vanzelf de vragen van de omvormer.

Pin 4 en 5 zijn het blauwe paar van een gewone UTP-kabel (T568B, de kleuren die de handleiding
ook bij de BAT-poort gebruikt). Een UTP-kabel met aan één kant een RJ45-stekker is dus genoeg; de
kabel gaat door het waterdichte deksel met wartel van de poortgroep (§6.6). Na het aansluiten de
meter inschakelen (zie hieronder).

**SYS COM-uitvoering (niet hier).** Volgens de paklijst (hoofdstuk 4, onderdeel E) zit de
SYS COM-stekker in de doos. De pinnen voor de meter spreken elkaar tegen: de metertabel (p. 29)
noemt pin 7/8, de pindefinitie (p. 24) gebruikt 7/8 voor de accu, oudere MIN TL-XH-handleidingen
noemen pin 5/6. Daar: proberen en kijken of "Omvormer pollt" ja wordt.

- Gebruik twisted pair (bv. één paar uit een UTP-kabel), A en B in hetzelfde paar. Bij korte
  afstand is een GND-draad niet nodig.

**Instellingen op de XH2** (display of ShinePhone-app):

| Menu / instelling | Waarde |
|---|---|
| Advanced → Export Limit | **Enable meter 1** (meter als bron, niet CT) |
| Export-limiet | **0 %** voor nul op de meter; eerst **100 %** tot Pm en het teken kloppen |
| Power Sensor | **uit**: niet nodig, Export Limit op Meter is genoeg |

**Instellingen op de controller** (webpagina, Instellingen):

| Instelling | Waarde |
|---|---|
| Na te bootsen meter | 1-fase meter (SDM120/SDM230): totaal van alle fasen als één waarde |
| Slave-adres / baudrate | 1 / 9600 |
| Teken omkeren | uit (aan als de omvormer bij teruglevering juist meer gaat leveren) |

Dit zijn de gebruikelijke Growatt-waarden; voor de XH2 nog niet bevestigd. Controleren en
bijstellen: zie "In bedrijf nemen".

## Omvormer uitlezen en naar Home Assistant sturen

De controller kan de omvormer ook zelf uitlezen, via een **tweede RS485-module** op een eigen UART. Dit
staat los van de nagebootste meter en er wordt niets naar de omvormer geschreven. Getest op
de MIN 4200TL-XH2, poort SYN: zowel met `modbus_poll.py --mode growatt` als met de controller zelf.

| T-Display S3 | Tweede MAX485-module | menuconfig |
|---|---|---|
| GPIO17 | DI | `INV_TX_GPIO` |
| GPIO18 | RO, via deler 10k/20k | `INV_RX_GPIO` |
| GPIO3 | DE + /RE (samen), 680 Ω naar GND | `INV_DE_GPIO` |
| 5V | VCC | |
| GND | GND | |

Deler: RO → 10 kΩ → GPIO18, en GPIO18 → 20 kΩ → GND.

| Omvormer, poort **SYN** | Kleur (T568B) | Klem op de MAX485-module |
|---|---|---|
| pin 3 (RS485A2, +) | groen-wit | **A** |
| pin 6 (RS485B2, −) | groen | **B** |

- Een module met automatische richting kan ook: RXD op GPIO17, TXD op GPIO18, GPIO3 los laten. Op
  3,3 V is de deler niet nodig.
- Op print v1 zijn GPIO3, 17 en 18 niet aangesloten: gebruik losse draadjes. Print v2 heeft de module en RJ45-bussen aan boord.
- Poort SYN pin 3/6 is volgens de RJ45-handleiding (§7.4.1) voor "third party monitoring equipment".
  Op een andere XH2 geeft die poort de registers 3000+ én 31000+, met de kWh-standen; de poort RS485
  (pin 1/2) alleen het VPP-protocol (31000+), zonder opbrengst in kWh. De nagebootste meter blijft op
  de poort Meter.

Aanzetten: webpagina, tab Instellingen, blok **Omvormer uitlezen**. Daar staan ook de poort (bepaalt
welke registers gelezen worden), het COM-adres, de baudrate en hoe vaak er gelezen wordt (standaard elke
5 s). De waarden staan op de statuspagina. Tussen twee vragen aan de omvormer zit altijd 1 s rust.

**Home Assistant:** zet "Naar Home Assistant sturen (MQTT)" aan en vul het IP-adres, de gebruikersnaam en
het wachtwoord van de broker in. De sensoren verschijnen vanzelf onder het apparaat "Growatt omvormer"
(MQTT discovery). Het wachtwoord staat onversleuteld in NVS en wordt niet teruggestuurd naar de
webpagina; MQTT zelf gaat zonder TLS over het eigen netwerk.

| Topic | Inhoud |
|---|---|
| `<hostnaam>/status` | `online` / `offline`: de controller |
| `<hostnaam>/omvormer/status` | `online` / `offline`: 60 s geen antwoord = offline (bv. 's nachts) |
| `<hostnaam>/omvormer/state` | JSON met alle waarden, na elke gelukte uitlezing |

- Met "Zonder WiFi-verbinding" aan is er geen MQTT; de waarden staan dan alleen op de statuspagina.
- "Opbrengst" is de AC-energie van de omvormer, "PV-energie" de DC-energie van de panelen (per string en samen).
- Alleen via poort SYN: opbrengst vandaag, PV-energie, IPM-temperatuur en bedrijfsuren. Voor zover bekend
  heeft het VPP-protocol die niet; die sensoren zijn er dan niet.
- Uploaden naar PVOutput doet Home Assistant, niet de controller.

## Regeling: eerst de Sessy, dan de omvormer

Een thuisaccu en een omvormer die allebei op nul op de meter regelen, werken elkaar tegen. Met deze
regeling (webpagina, Instellingen, blok **Regeling**) is de controller de baas. Hij leest elke 2 s de
Sessy uit via de lokale API en bepaalt wat de omvormer op poort Meter te zien krijgt:

| Situatie | De omvormer ziet | Gevolg |
|---|---|---|
| Sessy kan nog laden | altijd minstens 200 W afname | levert voluit; de Sessy regelt zelf op nul |
| Sessy vol, of laadt op zijn maximum terwijl er teruglevering is | de echte waarde | wordt geknepen |
| Langer dan 15 s teruglevering terwijl de Sessy niet meer gaat laden (bv. zelf lager begrensd) | de echte waarde | wordt geknepen |
| Sessy staat op IDLE, bv. door SessyPilot terwijl de auto laadt | de echte waarde | levert voluit aan huis en auto; alleen bij een overschot geknepen |
| Sessy 20 s niet bereikbaar | de echte waarde | wordt geknepen |
| Geen P1-data | vast 6000 W afname | levert voluit |

- **Op de omvormer:** Export Limit op Meter en **0 %**. Op 100 % doet de regeling niets.
- **Nodig:** gebruikersnaam en wachtwoord van de sticker op de Sessy, en WiFi. De Sessy staat op nul op
  de meter (NOM). De controller leest alleen en verandert niets in de Sessy.
- **Adres:** de batterij wordt zelf gevonden via mDNS (`_http._tcp`, naam begint met `sessy`, TXT
  `device=Sessy Dongle`), en opnieuw gezocht als hij niet meer antwoordt. Lukt dat niet, vul dan het
  IP-adres van de batterij in (niet dat van zijn P1-meter).
- **Maximaal laadvermogen:** elke minuut gelezen uit de Sessy (`max_power` in `/api/v1/system/settings`;
  staat niet in de officiële API-beschrijving). Lukt dat niet, dan geldt de waarde uit de instellingen.
- **Teruglevering tijdens knijpen** (standaard 50 W): de omvormer houdt dit aan, zodat de Sessy een
  overschot blijft zien en op zijn maximum blijft laden.
- **Reactie van de omvormer** (standaard 25 %): het deel van de afwijking dat de omvormer te zien
  krijgt. Hij vraagt de meter 10x per seconde, de P1-meter ververst 1x per seconde; met de volle
  afwijking kan hij doorschieten. Schommelt het, zet hem lager.
- Bij het in- en uitschakelen van grote apparaten blijft er kort afname of teruglevering.
- Pm op het display van de omvormer is met deze regeling niet het echte verbruik.
- **Nog niet getest op de omvormer.** De beslissing is doorgerekend in een simulatie op de pc; hoe snel
  de omvormer echt regelt, is niet bekend.

Bestanden: `main/regel.c/.h` (beslissing, test in `test/test_regel.c`), `main/sessy.c/.h` (uitlezen).

## Scherm

Het scherm draait met LVGL (via `espressif/esp_lvgl_port`) en ververst elke 0,5 s.
De **rechterknop (GPIO14)** wisselt tussen twee schermen (5 s vasthouden: WiFi wissen, zie hieronder):

- **Hoofdscherm**: netto vermogen groot in beeld, groen bij teruglevering en oranje bij afname;
  daaronder het netto vermogen per fase (L1/L2/L3) en de totaalstanden afname/teruglevering (kWh).
  Onderaan staat hoe oud de P1-data is (rood "P1 VERLOPEN" na de ingestelde max. leeftijd) en of de omvormer de
  meter de laatste 10 s heeft uitgevraagd. Rechtsboven staat het IP-adres.
- **Diagnose**: IP-adres en hostnaam, spanning per fase, afname en teruglevering uit P1, de waarde
  die aan de omvormer wordt gemeld (met offset en teken) en alle tellers.

Staat het beeld op zijn kop, zet dan "Beeld 180 graden draaien" aan op de webpagina
(Instellingen → Scherm). De helderheid staat daar ook, als schuifregelaar: die werkt direct en wordt
bewaard bij het loslaten, zonder herstart. De verlichtingschip (AW9364) kent 16 vaste standen, dus de
helderheid verspringt per ~6 %. Lukt het starten van het scherm niet, dan draait de controller gewoon door
en staat de fout in de log.

## WiFi instellen (SoftAP)

WiFi-gegevens staan niet in de firmware of in `sdkconfig`, maar in NVS (zelfde aanpak als SessyPilot).

1. Zijn er geen gegevens opgeslagen, dan start de controller een open WiFi-netwerk **`InverterController-Setup`**.
   Het scherm toont die naam en het adres.
2. Verbind met `InverterController-Setup`. De webpagina opent vanzelf (anders: **http://192.168.4.1**), op het
   blok WiFi-netwerk, en zoekt de netwerken in de buurt.
3. Kies je netwerk, vul het wachtwoord in en kies **Verbinden**. De controller verbindt meteen, zonder
   herstart, en bewaart de gegevens pas als dat gelukt is. Lukt het niet (verkeerd wachtwoord, netwerk
   niet gevonden), dan staat de reden op de pagina en blijft alles zoals het was.
4. Na het verbinden staat het nieuwe adres op de pagina en rechtsboven op het scherm. Het netwerk
   `InverterController-Setup` gaat een minuut later uit. Je telefoon kan het al eerder kwijtraken: bij het
   verbinden gaat het naar het kanaal van je thuisnetwerk.

Een ander netwerk kiezen kan ook later, op de pagina (tab Instellingen, blok WiFi-netwerk onder Netwerk), op dezelfde
manier. Staat bij ESP-NOW "Zonder WiFi-verbinding" aan, dan zet verbinden die vanzelf uit.

Geen toegang meer tot de pagina (bv. ander netwerk): **houd de rechterknop (GPIO14) 5 s ingedrukt**.
De gegevens worden gewist en de controller herstart in setup-modus. Een kort druk wisselt alleen het scherm.
Komt er in setup-modus geen P1-data binnen, dan levert de omvormer voluit (zie "Zonder P1-data").

## P1-data via de CC1101-radio (primair)

De P1 Transmitter stuurt elke seconde een klein radiopakket met de P1-waarden (44 bytes,
versleuteld 57 bytes over de lucht). Dat is de hoofdverbinding; WiFi/UDP is reserve. Zolang er de laatste 3 s een geldig radiopakket binnenkwam,
negeert de controller de UDP-telegrammen (`RADIO_PRIMARY_HOLD_MS`). Valt de radio weg, dan neemt
UDP het binnen 3 s over. Met ESP-NOW als WiFi-route is er geen voorrang nodig: beide routes dragen
hetzelfde pakket en het eerste exemplaar telt. De radio werkt ook zonder WiFi, dus ook in setup-modus.

Module: E07-M1101D-SMA (CC1101, 433 MHz) met antenne.

| CC1101 (E07) | T-Display S3 | `radio_config.h` |
|--------------|--------------|------------------|
| 1 GND        | GND          |                  |
| 2 VCC        | 3V3          |                  |
| 3 GDO0       | GPIO16       | `RADIO_GDO0_GPIO` (pakket ontvangen) |
| 4 CSN        | GPIO21       | `RADIO_CSN_GPIO`  |
| 5 SCK        | GPIO12       | `RADIO_SCK_GPIO`  |
| 6 MOSI       | GPIO11       | `RADIO_MOSI_GPIO` |
| 7 MISO       | GPIO13       | `RADIO_MISO_GPIO` |
| 8 GDO2       | niet aansluiten |               |

Instellingen (in `main/radio_config.h`, **in beide projecten gelijk houden**):

| | |
|---|---|
| Frequentie | 434,420 MHz (SRD-band 433,05-434,79 MHz: max. 10 mW, max. 10 % zendtijd; gebruikt ~1 %) |
| Modulatie | 2-GFSK, 38,4 / 19,2 / 9,6 kbps (menuconfig) met passende deviatie en bandbreedte (101 / 81 / 68 kHz) |
| Ontvangst | 6 preamble-bytes, sync 30/32 alleen na een herkende preamble (PQT 3); ontvanger gaat na elk pakket naar IDLE en start RX opnieuw (met herkalibratie), en herkalibreert ook na 10 s zonder pakket |
| Pakket | 57 bytes, AES-128-CCM (zie hieronder); CRC, adres (0x5A) en sync-woord (0xC57A) in de CC1101 |
| Zendvermogen | ~10 dBm (maximum van de E07-M1101D-SMA) |

Pinnen en RF-instellingen staan bewust in een header en niet in menuconfig: een wijziging hercompileert
dan alleen `main` en niet het hele project. Radio aan/uit en de datasnelheid staan op de webpagina
(**in beide projecten gelijk**). Lagere snelheid = gevoeliger ontvanger, maar langere zendtijd:
bij 1 pakket per seconde ~1,5 % (38,4k), ~3 % (19,2k) of ~6 % (9,6k); de limiet in deze band is 10 %.
Lager dan 9,6 kbps kan daardoor niet bij 1 pakket per seconde.

### Versleuteling (AES-128-CCM)

Elk radiopakket is versleuteld én geauthenticeerd met AES-128-CCM (hardware-AES van de ESP via
mbedTLS, `main/radio_crypt.c`). Over de lucht gaan 57 bytes: type, opstartteller en pakketteller
van de zender (leesbaar maar beschermd), 40 bytes versleutelde P1-waarden en een MIC van 8 bytes.
- **Sleutel**: `main/radio_key.h`, in beide projecten gelijk. Aangemaakt met
  `python tools/make_radio_key.py` (in de p1-transmitter); dat schrijft beide bestanden en toont de
  sleutel niet. Nieuwe sleutel: `--force`, daarna **beide** apparaten opnieuw bouwen en flashen.
  Houd het bestand privé.
- **Nonce**: opstartteller (in NVS, +1 bij elke start) + pakketteller, dus nooit herhaald.
- **Replay**: de controller accepteert alleen een hogere (opstartteller, pakketteller) dan de laatst
  geaccepteerde en bewaart de opstartteller in NVS. Na een herstart van de controller zelf kan een
  opgenomen pakket uit de huidige zenderrun nog één keer geaccepteerd worden.
- Verliest de zender zijn NVS (volledig wissen), dan begint de opstartteller opnieuw; de controller
  accepteert dat na 30 geldige pakketten op rij.
- Afgekeurde pakketten (verkeerde sleutel, gemanipuleerd, oude onversleutelde firmware) tellen als
  "fout" en staan in de log. ESP-NOW gebruikt precies hetzelfde versleutelde pakket. UDP via WiFi is
  niet versleuteld (alleen binnen het eigen netwerk).

Op het scherm staat onderaan de bron: "P1 radio -61 dBm, 0.4 s", "P1 ESP-NOW -55 dBm, 0.4 s" of
"P1 wifi, 0.4 s" (UDP). Het
diagnosescherm toont ontvangen, gemiste (volgnummer) en foute radiopakketten, de RSSI van het
laatste pakket en de **ruisvloer** (mediaan van de RSSI tussen de pakketten over 10 s). Ligt de
ruis hoog (bv. boven -95 dBm), dan is storing het probleem en niet de afstand: zet de antenne
dan verder van de T-Display en de USB-kabel.

Bij het opstarten leest de controller alle CC1101-registers terug. Wijken ze af, dan staat in de groep
Radio "Registers bij opstarten: N WIJKEN AF" met het eerste verschil: de instellingen komen dan niet in
de chip aan (bedrading, SPI).

Met de instelling **Radio-diagnose** (P1-ontvangst, standaard uit, werkt direct) toont de statuspagina
een groep Radio-diagnose:
- **Registers bij opstarten**: alle goed teruggelezen.
- **Instellingen kwijt**: elke minuut, en na elke herkalibratie bij stilte, vergelijkt de controller
  de registers met wat hij schreef (behalve de kalibratieregisters). Valt de CC1101 even zonder
  voeding (los contact op 3V3/GND, spanningsdip), dan start hij met fabrieksinstellingen maar reageert
  hij nog gewoon. De controller telt dat, toont het eerste verschil en stelt de chip opnieuw in.
- **Door de chip weggegooid**: ontvangsten die de CC1101 zelf afbrak (CRC of adres fout, autoflush).
  Die tellen niet als "fout". Loopt dit op terwijl er niets ontvangen wordt, dan komt er wel signaal
  binnen maar verminkt; blijft het 0, dan komt er niets binnen.
en verder:
- **Frequentiefout** (laatste / laagste / hoogste): het verschil tussen de frequentie van de zender en
  die van de ontvanger, zoals de CC1101 het per pakket meet (FREQEST, stappen van ~1,6 kHz). Het is
  een verschil: het zegt niet welke van de twee afwijkt. De ontvanger corrigeert tot ~25 kHz (38.4k).
  Bij een gezonde verbinding verschilt de waarde per pakket hooguit een paar stappen.
- **LQI** van het laatste pakket: kwaliteit van de demodulatie, lager is schoner.
- **Stiltes > 10 s**: hoe vaak er meer dan 10 s tussen twee pakketten zat, de laatste en de langste.
- **Herkalibraties bij stilte**: komt er 10 s niets binnen, dan kalibreert de ontvanger opnieuw en
  start RX opnieuw. Een kalibratie die bij het opstarten slecht uitviel (gezien: na een herstart de
  helft of niets ontvangen) herstelt zich zo vanzelf.

In de log staat elke
10 s een regel `radio aan: ok ...`. Bij het opstarten staat er `CC1101 gevonden (PARTNUM ... VERSION
0x14)`; staat er `Geen CC1101 gevonden`, controleer dan de bedrading.

## P1-data aanleveren (UDP, reserve)

De controller luistert op UDP-poort 5005 (instelbaar) naar **ruwe DSMR-telegrammen**, precies
zoals ze uit de P1-poort komen (`/` ... `!CRC`). De P1-ESP in de meterkast hoeft dus alleen
elk telegram door te sturen; parsen en de CRC-controle doet de controller.

- Eén telegram per datagram werkt het eenvoudigst; opgeknipt over meerdere datagrammen mag ook.
- De controller kondigt zich via **mDNS** aan als service `_p1udp._udp` (host `inverter-controller.local`).
  De P1 Transmitter vindt hem daardoor automatisch; je hoeft geen vast IP-adres in te stellen.
  Let op: mDNS werkt alleen binnen één VLAN, tenzij je een mDNS-reflector gebruikt.
- Testen zonder P1-ESP: `python tools/p1_udp_test.py <ip-controller> --net -800`
  (of `--sweep` om het vermogen op en neer te laten lopen).

## Bouwen (ESP-IDF v5.3 of nieuwer)

```
idf.py set-target esp32s3
idf.py menuconfig        # optioneel: "Inverter Controller": GPIO's en de standaardwaarden
# mDNS, LVGL en esp_lvgl_port worden bij de eerste build automatisch gedownload
idf.py build flash monitor
```

Daarna kan een nieuwe versie ook via de webpagina (zie "Webpagina"). Belangrijkste instellingen
(webpagina, standaard uit menuconfig):

| Optie | Standaard | Toelichting |
|---|---|---|
| Na te bootsen meter | 1-fase (SDM120/230) | netto totaal L1+L2+L3 in de L1-registers (0x000C) en totaal (0x0034) |
| Slave-adres / baudrate | 1 / 9600 | aanpassen als de omvormer iets anders vraagt (zie log) |
| Teken omkeren | uit | SDM-conventie: + = afname van het net |
| Offset (W) | 0 | bv. +30 W: de omvormer houdt een kleine afnamemarge aan |
| Max. leeftijd P1-data | 5000 ms | daarna geldt "Zonder P1-data", zie hieronder |

**Zonder P1-data** (langer dan de max. leeftijd niets ontvangen, bv. omdat de P1 Transmitter uit staat)
meldt de controller de omvormer vast **6000 W afname**. De omvormer levert dan alles wat de zon geeft, en
wordt dus ook niet geknepen als de Sessy vol is: er kan dan teruglevering zijn. De meterstanden en
spanningen in de registers blijven de laatst bekende. De statuspagina en het scherm tonen streepjes. Zodra
er weer P1-data is, geldt de echte waarde. Alleen de eerste seconden na het opstarten antwoordt de controller niet.

## In bedrijf nemen

1. Controller flashen en WiFi instellen via `InverterController-Setup` (zie hierboven); in de monitor verschijnen
   het IP-adres en elke 10 s een status-regel. Dezelfde gegevens staan op http://inverter-controller.local.
2. `tools/p1_udp_test.py` of de echte P1-ESP laten zenden; controleer `telegrammen ok` en `net`.
3. Optioneel: zonder omvormer testen met een USB-RS485-dongle:
   `python tools/modbus_poll.py COM5` (pip install pyserial). Zonder dongle kan het ook met een
   USB-TTL-adapter (FTDI, CP2102, CH340) en een RS485-module die zelf de richting schakelt
   (pinnen GND, RXD, TXD, VCC; geen DE/RE): FTDI-TX op RXD, FTDI-RX op TXD (geen antwoord:
   verwisselen), GND en VCC. Een MAX485-module met DE/RE werkt hier niet, het script stuurt geen
   DE aan.

   Hetzelfde script leest ook de omvormer zelf uit (Modbus-master, 9600 8N1, adres 1). Volgens
   de RJ45-handleiding (§7.4.1) is poort **SYN pin 3 (A) / 6 (B)** voor monitoring door derden en
   poort **RS485 pin 1 (A) / 2 (B)** voor het VPP-protocol:
   - `--mode growatt`: input-registers 3000+ (RTU II, MIN TL-X/XH): PV per string, AC, net, opbrengst.
   - `--mode vpp`: input-registers 31000+ (VPP-protocol).
   - `--mode raw --start 3000 --count 60 [--fc 3]`: ruwe registers.
   - `--mode meter --watt 500 [--auto] [--log bestand]`: speel zelf de meter op poort Meter, met
     dezelfde registers als de firmware. Pm op het display hoort dan 500 W te tonen.

   De registerkaarten komen uit overnames van Growatts protocol-documenten
   ([V1.39](https://0xaha.github.io/Growatt_ModbusTCP/developer/protocol-v139/),
   [VPP](https://0xaha.github.io/Growatt_ModbusTCP/developer/protocol-vpp/)). Op de XH2 werkt `--mode growatt` op poort SYN; `--mode vpp` is niet getest.
4. Aansluiten op de omvormer. In het menu: Advanced → Export Limit → **Enable meter 1**,
   limiet **0 %**.
5. In de log kijken:
   - `polls` loopt op → de omvormer vraagt de meter uit. Alleen geldige frames (CRC goed) voor ons
     slave-adres tellen als poll; ook "Omvormer pollt" kijkt daarnaar.
   - `beantwoord` gelijk aan `polls` → goed.
   - `ander adres` loopt op → slave-adres aanpassen.
   - `CRC-fout/ruis` loopt op → baudrate/pariteit of A/B omgedraaid. Brokjes korter dan een
     Modbus-frame tellen hier ook (storing op de lijn). De RX-pin heeft een interne pull-up, zodat
     hij zonder transceiver stil blijft.
   - Regel "Omvormer vraagt onbekend register" → doorgeven; dan voegen we dat register toe.
6. Teken controleren: bij teruglevering moet de omvormer afknijpen. Gebeurt het omgekeerde,
   zet "Teken omkeren" aan.
7. **Failsafe testen**: zet de P1 Transmitter uit. Na 5 s staat op de statuspagina "geen P1-data: omvormer
   levert voluit" en moet de omvormer op vol vermogen gaan.

## Bestanden

- `main/dsmr.c/.h`: DSMR 4/5-parser met CRC-16/ARC
- `main/sdm_core.c/.h`: SDM-registermap (float, big-endian) en Modbus RTU-slave (fn 03/04)
- `main/main.c`: wifi, ontvangst via UDP, ESP-NOW en radio (gedeelde replay-controle), RS485 half-duplex (RTS = DE), status-log, snapshot voor het scherm
- `main/growatt_core.c/.h`: registers van de omvormer decoderen; `main/growatt.c/.h`: uitlezen via de tweede UART
- `main/ha_mqtt.c/.h`: waarden via MQTT naar Home Assistant, met automatische aanmelding
- `main/display.c/.h`: ST7789 via i80-bus, LVGL-schermen, knop GPIO14
- `main/wifi_setup.c/.h`: WiFi-gegevens in NVS, setup-AP met DNS-omleiding, netwerken zoeken en verbinden zonder herstart (gedeeld met p1-transmitter, alleen de AP-naam verschilt)
- `main/cc1101.c/.h`, `main/p1_radio.c/.h`: CC1101-driver en radiopakket (zelfde bestanden als in de
  p1-transmitter; samen wijzigen)
- `main/radio_config.h`: radiopinnen en -instellingen
- `main/radio_crypt.c/.h`: AES-128-CCM van het radiopakket (zelfde bestanden in beide projecten)
- `main/radio_key.h`: gedeelde sleutel (gegenereerd, privé houden)
- `main/settings.c/.h`: tabel met alle instellingen (standaard uit menuconfig, opgeslagen in NVS)
- `main/cfg_store.c/.h`, `main/webui.c/.h/.html`, `main/maint_ap.c/.h`: instellingen-opslag,
  webpagina met OTA en onderhouds-AP (zelfde bestanden in beide projecten; samen wijzigen)
- `partitions.csv`: nvs, 2x app van 4 MB (OTA), otadata
- `test/test_core.c`: tests op de pc: `gcc -Imain test/test_core.c main/dsmr.c main/sdm_core.c -lm`
- `test/test_growatt.c`: idem voor het uitlezen van de omvormer:
  `gcc -Imain test/test_growatt.c main/growatt_core.c main/sdm_core.c main/dsmr.c -lm`
- `tools/`: testzender voor P1 via UDP en een Modbus-poller

## Licentie

Copyright 2026 Jacco Bezemer.

- **Firmware, tests en tools** (alles buiten `hardware/`): [Mozilla Public License 2.0](LICENSE).
- **Hardware** (`hardware/`: schema, print, gerbers en behuizing):
  [CERN-OHL-W-2.0](hardware/LICENSE).

Gebruik op eigen risico: er is geen garantie, zie de licentieteksten.
