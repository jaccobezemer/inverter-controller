# P1-meterbrug: schema en print (KiCad 10)

Open `p1_meterbrug.kicad_pro` in KiCad 10. De eigen symbolen (T-Display S3, E07-M1101D-SMA,
MAX485-module) en footprints staan in `p1_meterbrug.kicad_sym` en `p1_meterbrug.pretty`; de
bibliotheektabellen in deze map verwijzen daar al naar.

- Print 64 × 43,5 mm, 2 lagen, GND-vlak op beide lagen. R1–R3 zijn 0805 (handsoldeer-pads) aan de
  bovenkant, de rest is through-hole.
- De CC1101 zit aan de **onderkant**, in het midden van de print (onder de T-Display); al het andere zit boven.
- Vier bevestigingsgaten voor M2,6 (gat 2,9 mm, kop 4,0 mm), 3 mm uit de hoeken: 58 × 37,5 mm
  hart-op-hart. Rond elk gat blijft het koper 2,3 mm van het midden.
- ERC 0, DRC 0 fouten, 0 onverbonden, schema en print gelijk (KiCad 10.0.8).
- Gerbers v1: `gerber/` en ingepakt in `p1_meterbrug_gerbers_v1.zip` (koper, soldeermasker en opdruk
  van beide zijden, printrand, boorbestanden PTH en NPTH apart). Upload de zip bij de printfabrikant.

## Onderdelen

| Ref | Waarde | Opmerking |
|---|---|---|
| U1 | LilyGO T-Display S3 | op 2 busstrips 1×12, scherm boven, USB-C aan de linkerrand |
| U2 | Ebyte E07-M1101D-SMA | CC1101 433 MHz, in een 2×4 bus-header aan de **onderkant**; SMA bij de onderrand |
| U3 | MAX485-module (MAX485CSA, 5 V) | [AliExpress 1005009455421711](https://nl.aliexpress.com/item/1005009455421711.html), op 2 busstrips 1×4 |
| R1 | 680 Ω, 0805 | pull-down DE/RE (zender uit tijdens het opstarten) |
| R2 | 10 kΩ, 0805 | deler RO (5 V) → GPIO1 |
| R3 | 20 kΩ, 0805 | deler RO, naar GND |
| H1–H4 | gat 2,9 mm voor M2,6 | geen koper; de bovenste twee liggen onder de T-Display |

## Voeding

Altijd via de USB-C van de T-Display. De 5V-pin van de T-Display voedt de RS485-module, de 3V-pin
van header P1 (aan de USB-kant) de CC1101. De andere 3V-pin (P2, naast GPIO1) is niet aangesloten.

## Pinnen (T-Display S3)

| GPIO | Functie | Instelling |
|---|---|---|
| 1 | RS485 RX (van RO, via deler R2/R3) | menuconfig `RS485_RX_GPIO` |
| 2 | RS485 TX (naar DI) | menuconfig `RS485_TX_GPIO` |
| 10 | RS485 DE + /RE (R1 680 Ω naar GND) | menuconfig `RS485_DE_GPIO` |
| 12 | CC1101 SCK | `radio_config.h` |
| 11 | CC1101 MOSI | `radio_config.h` |
| 13 | CC1101 MISO | `radio_config.h` |
| 21 | CC1101 CSN | `radio_config.h` |
| 16 | CC1101 GDO0 (pakket ontvangen) | `radio_config.h` |

Dit zijn de bestaande pinnen uit de firmware; daar verandert niets. GDO2 is niet aangesloten.

## RS485 op 5 V

- De MAX485CSA is een 5V-chip (minimaal 4,75 V) en krijgt 5 V. RO is dan 5 V: R2 10k / R3 20k
  maken daar 3,3 V van voor GPIO1. DI en DE/RE krijgen 3,3 V van de ESP; dat is genoeg (hoog ≥ 2 V).
- De module heeft 10 kΩ-pull-ups naar VCC op RO, RE, DE en DI (volgens de gangbare schema's van
  deze module; meet het na). Daarom is de pull-down op DE/RE 680 Ω in plaats van 10 kΩ: met 10 kΩ
  komt DE tijdens het opstarten op ± 2,5 V en staat de zender aan. Met 680 Ω is het ± 0,6 V.
- De 120 Ω-afsluitweerstand op de module (R7) blijft zitten zolang de meterbrug aan het eind van de
  kabel zit.

## Montage

- **T-Display S3 op twee busstrips 1×12** (2,54 mm, rijen 22,86 mm uit elkaar), scherm boven,
  USB-C naar de linkerrand. Onder de T-Display zit R3; gebruik busstrips van ± 8,5 mm hoog.
- **MAX485-module op twee busstrips 1×4**, componentzijde boven. De opdruk op de print (DI/DE/RE/RO
  en GND/A/B/VCC) moet overeenkomen met de opdruk op de module. R1 en R2 liggen onder de module.
- **CC1101-module aan de onderkant** in een 2×4 bus-header (de bus-header op de onderkant zetten en
  aan de bovenkant solderen). De module hangt met de componentzijde naar beneden, de header naar
  de bovenrand, de SMA naar de onderrand. De opdruk aan de onderkant (rechthoek om de header, pin 1
  gemarkeerd) laat de stand zien.
- Door de module aan de onderkant kan de print niet plat liggen: gebruik afstandsbussen van
  minstens 15 mm (bus-header ± 8,5 mm plus de module). De antenne steekt onder de print uit, voorbij
  de onderrand.
- A en B gaan op de **schroefklem van de module zelf**, naar SYS COM pin 5 (A) en 6 (B) van de
  Growatt (zie de hoofd-README). De A/B-pinnen van de module zitten alleen mechanisch in de
  busstrip; op de print zijn ze niet aangesloten.
- Schroef de print eerst vast en zet daarna de T-Display erop: de twee bovenste gaten zitten onder
  de T-Display. Een M2,6-schroefkop past eronder op busstrips van ± 8,5 mm.

## Na te meten vóór je de print bestelt

- **Afstand tussen de twee headers van de MAX485-module.** De footprint gaat uit van 40,64 mm
  (1,6 inch), de gangbare maat van deze module (44,5 × 14 mm). De productpagina geeft alleen de
  buitenmaat.
- De pinafstand van de T-Display S3 (22,86 mm tussen de rijen) komt uit de LilyGO-pinout en
  winkelgegevens; de lengte van het bordje (± 62 mm) is gemeten op een foto.
