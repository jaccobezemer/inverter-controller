# Inverter Controller: schema en print (KiCad 10)

Open `inverter_controller.kicad_pro` in KiCad 10. De eigen symbolen (T-Display S3, E07-M1101D-SMA,
MAX485-module) en footprints staan in `inverter_controller.kicad_sym` en `inverter_controller.pretty`; de
bibliotheektabellen in deze map verwijzen daar al naar.

**Stand:** schema en print zijn **v2** (nog niet besteld of gebouwd). De gerbers in `gerber/` en
`p1_meterbrug_gerbers_v1.zip` zijn van **v1**, de print die nu in gebruik is. Het ontwerp van v1 staat in
de git-geschiedenis (commit `b014f65`).

- Print 78 × 46 mm, 2 lagen, GND-vlak op beide lagen, onderling verbonden met via's. R1–R6 zijn 0805
  (handsoldeer-pads) aan de bovenkant, de rest is through-hole.
- **Bovenkant:** T-Display S3 en de RJ45-bussen J1 (Meter) en J2 (SYN) langs de onderrand.
- **Onderkant:** de CC1101 in het midden en de twee RS485-modules, een kwartslag gedraaid: U3 links
  (onder de T-Display), U4 rechts.
- Vier bevestigingsgaten voor M2,6 (gat 2,9 mm, kop 4,0 mm): 39 × 22,1 mm hart-op-hart, op 19,5 en
  58,5 mm van links en 3,2 en 25,3 mm van boven. Rond elk gat blijft het koper 2,3 mm van het midden.
  De onderste 20 mm, waar de RJ45-stekkers in gaan, moet de behuizing ondersteunen.
- ERC 0, DRC 0, 0 onverbonden, schema en print gelijk (KiCad 10.0.8).
- Gerbers voor v2 zijn nog niet gemaakt: eerst de RJ45-bus passen, zie "Na te meten".

## Onderdelen

| Ref | Waarde | Opmerking |
|---|---|---|
| U1 | LilyGO T-Display S3 | op 2 busstrips 1×12 aan de bovenkant, USB-C aan de linkerrand |
| U2 | Ebyte E07-M1101D-SMA | CC1101 433 MHz, aan de **onderkant**; de SMA steekt buiten de onderrand |
| U3 | MAX485-module (MAX485CSA, 5 V) | [AliExpress 1005009455421711](https://nl.aliexpress.com/item/1005009455421711.html), aan de **onderkant**, links; nagebootste meter |
| R1 | 680 Ω, 0805 | pull-down DE/RE (zender uit tijdens het opstarten) |
| R2 | 10 kΩ, 0805 | deler RO (5 V) → GPIO1 |
| R3 | 20 kΩ, 0805 | deler RO, naar GND |
| U4 | MAX485-module (MAX485CSA, 5 V) | aan de **onderkant**, rechts; omvormer uitlezen |
| R4 | 680 Ω, 0805 | pull-down DE/RE van U4 |
| R5 | 10 kΩ, 0805 | deler RO van U4 (5 V) → GPIO18 |
| R6 | 20 kΩ, 0805 | deler RO van U4, naar GND |
| J1 | RJ45-bus "Meter", 8P8C haaks, afgeschermd | [AliExpress 1005002319589511](https://nl.aliexpress.com/item/1005002319589511.html); pin 5 = A, pin 4 = B van U3 |
| J2 | RJ45-bus "SYN", zelfde type | pin 3 = A, pin 6 = B van U4 |
| H1–H4 | gat 2,9 mm voor M2,6 | geen koper; alle vier onder de T-Display |

## Voeding

Altijd via de USB-C van de T-Display. De 5V-pin van de T-Display voedt de twee RS485-modules, de 3V-pin
van header P1 (aan de USB-kant) de CC1101. De andere 3V-pin (P2, naast GPIO1) is niet aangesloten.

## Pinnen (T-Display S3)

| GPIO | Functie | Instelling |
|---|---|---|
| 1 | RS485 RX (van RO, via deler R2/R3) | menuconfig `RS485_RX_GPIO` |
| 2 | RS485 TX (naar DI) | menuconfig `RS485_TX_GPIO` |
| 10 | RS485 DE + /RE (R1 680 Ω naar GND) | menuconfig `RS485_DE_GPIO` |
| 18 | RS485 RX van U4 (van RO, via deler R5/R6) | menuconfig `INV_RX_GPIO` |
| 17 | RS485 TX van U4 (naar DI) | menuconfig `INV_TX_GPIO` |
| 3 | RS485 DE + /RE van U4 (R4 680 Ω naar GND) | menuconfig `INV_DE_GPIO` |
| 12 | CC1101 SCK | `radio_config.h` |
| 11 | CC1101 MOSI | `radio_config.h` |
| 13 | CC1101 MISO | `radio_config.h` |
| 21 | CC1101 CSN | `radio_config.h` |
| 16 | CC1101 GDO0 (pakket ontvangen) | `radio_config.h` |

Dit zijn de bestaande pinnen uit de firmware; daar verandert niets. GDO2 is niet aangesloten.

## RS485 op 5 V

- De MAX485CSA is een 5V-chip (minimaal 4,75 V) en krijgt 5 V. RO is dan 5 V: R2 10k / R3 20k
  maken daar 3,3 V van voor GPIO1 (bij U4: R5 / R6 voor GPIO18). DI en DE/RE krijgen 3,3 V van de ESP; dat is genoeg (hoog ≥ 2 V).
- De module heeft 10 kΩ-pull-ups naar VCC op RO, RE, DE en DI (volgens de gangbare schema's van
  deze module; meet het na). Daarom is de pull-down op DE/RE 680 Ω in plaats van 10 kΩ: met 10 kΩ
  komt DE tijdens het opstarten op ± 2,5 V en staat de zender aan. Met 680 Ω is het ± 0,6 V.
- De 120 Ω-afsluitweerstand op de module (R7) blijft zitten zolang de controller aan het eind van de
  kabel zit.

## Montage

- **Eerst de weerstanden**, dan de onderkant, dan de bovenkant.
- **RS485-modules aan de onderkant**, componentzijde van de print af, de kant met A/B naar de onderrand
  (bij de RJ45-bussen). De opdruk op de print (RO/RE/DE/DI en VCC/B/A/GND) moet overeenkomen met de module.
- **CC1101-module aan de onderkant**, componentzijde naar beneden, SMA naar de onderrand. Knip de
  pinnen van de RJ45-bussen kort af als ze de modules raken.
- **T-Display S3 op twee busstrips 1×12** (rijen 22,86 mm uit elkaar), scherm boven, USB-C naar de
  linkerrand. Schroef de print eerst vast: alle vier de gaten zitten onder de T-Display. Daar
  zitten ook R1–R3; gebruik busstrips van ± 8,5 mm hoog.
- **Kabels:** gewone rechte UTP-kabels, J1 naar poort Meter en J2 naar poort SYN van de omvormer. De
  schroefklemmen op de modules blijven leeg.

## Na te meten vóór je de print bestelt

- **RJ45-bus (J1, J2).** De verkoper geeft geen bruikbare maten. De footprint
  `Connector_RJ:RJ45_RCH_RC01937` is gekozen door pinnen, plastic pennen en afschermlippen op de
  productfoto te vergelijken. Druk de print 1:1 af en leg de bus erop.
  - Footprint: pinrijen 2,54 mm uit elkaar en 1,27 mm versprongen, plastic pennen 11,43 mm en
    afschermlippen 15,7 mm hart-op-hart.
  - Voorkant van de bus: volgens de footprint 0,8 mm binnen de printrand, volgens de foto ongeveer
    gelijk met de rand. Meet dit voor de behuizing.
- **RS485-module:** de headerafstand is 42,0 mm (gemeten; op v1 stond 40,64 mm). Controleer op dezelfde
  afdruk of beide pinrijen recht tegenover elkaar zitten.
- De pinafstand van de T-Display S3 (22,86 mm tussen de rijen) komt uit de LilyGO-pinout en
  winkelgegevens; de lengte van het bordje (± 62 mm) is gemeten op een foto.

## Verschillen met v1

- Tweede RS485-module U4 (R4–R6) op GPIO3, 17 en 18: geen losse draadjes meer.
- RJ45-bussen in plaats van de schroefklemmen; A en B lopen nu over de print.
- Headers van de RS485-module 42,0 mm uit elkaar.
- CC1101 lager: de module ligt gelijk met de onderrand en de hele SMA-connector steekt erbuiten.
- De firmware verandert niet.
- Eigen behuizing in [`behuizing_v2/`](behuizing_v2/README.md); die in `behuizing/` is voor v1 en past niet.

## Licentie

Copyright Jacco Bezemer 2026.

This source describes Open Hardware and is licensed under the CERN-OHL-W v2. You may redistribute and
modify this source and make products using it under the terms of the CERN-OHL-W v2
(https://ohwr.org/cern_ohl_w_v2.txt, see [LICENSE](LICENSE)). This source is distributed WITHOUT ANY
EXPRESS OR IMPLIED WARRANTY, INCLUDING OF MERCHANTABILITY, SATISFACTORY QUALITY AND FITNESS FOR A
PARTICULAR PURPOSE. Please see the CERN-OHL-W v2 for applicable conditions.

Source location: https://github.com/jaccobezemer/inverter-controller
