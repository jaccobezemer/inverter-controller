# Behuizing P1-meterbrug (OpenSCAD)

![Behuizing geopend](voorbeeld.png)

Wandbehuizing voor print v1 (64 × 43,5 mm): onderbak, klikdeksel met schermvenster en twee losse
knopjes. Buitenmaat 70,2 × 49,7 × 34,3 mm, zonder antenne. Nog niet geprint of gepast.

| Bestand | Wat |
|---|---|
| `p1_meterbrug_behuizing.scad` | het ontwerp; alle maten staan bovenin |
| `onderbak.stl`, `deksel.stl`, `knop.stl` | printklaar, liggen al goed (knop 2x printen) |
| `voorbeeld.png` | afbeelding |

## Gemeten hoogtes

Gemeten op de gebouwde print, vanaf de **onderkant van de print**. Zitten de modules bij jou anders
(bijvoorbeeld de CC1101 in een bus-header), pas ze dan aan in het `.scad`-bestand.

| Variabele | Maat | Wat |
|---|---|---|
| `glas_top` | 18,5 mm | omhoog tot de bovenkant van het schermglas |
| `sma_hart` | 4,5 mm | omlaag tot het hart van de SMA-connector |
| `klem_top` | 15,7 mm | omhoog tot de bovenkant van de schroefklem op de RS485-module |

De plaats van scherm, knoppen, USB-C en resetknop komt uit het 3D-model van LilyGO
(`t-display-s3-full.stp`), de rest uit `p1_meterbrug.kicad_pcb`.

## Openingen

- **Links:** USB-C en een gat van 6 mm voor de RS485-kabel. Leg de kabel in de gleuf voordat het
  deksel erop gaat, met een kabelbinder aan de binnenkant als trekontlasting.
- **Onder:** antenne, gat van 12 mm. De SMA-connector van v1 eindigt gelijk met de printrand en ligt
  dus ± 3 mm diep in de wand. De voet van de antenne moet door het gat passen; anders is een kort
  SMA-verlengstuk nodig. Het hart ligt 4,5 mm onder de print: een zeskantmoer van 8 mm (4,6 mm uit het
  hart op de punten) raakt net de printrand. Pas de antenne dus eerst op de losse print.
- **Boven:** gaatje van 2 mm voor de resetknop (paperclip).
- **Voor:** schermvenster, twee knopjes en ventilatie.

## Ophangen

Twee schroeven met een kop van hoogstens 7,5 mm, horizontaal 40 mm uit elkaar. Laat de kop 3 mm
uit de muur steken. De ophanggaten werken in beide richtingen, dus de antenne kan omlaag of omhoog.
Hangt de antenne omhoog, draai het scherm dan 180° via de instellingenpagina.

De schroefkoppen zitten in de kast achter de print. Steek ze niet verder uit dan nodig.

## Printen

- Geen support nodig. Laaghoogte 0,2 mm, 3 wandlijnen, 15-20 % vulling, bij voorkeur PETG.
- Onderbak met de achterkant op het bed, deksel met de voorkant op het bed, knopje 2x.
- Sluit het deksel te strak of te los, verander dan `pas` (nu 0,15 mm per kant).

## In elkaar zetten

1. Schroef de print vast met 4 zelftappende schroeven M2,6 × 6 mm. De bovenste twee zitten onder de
   T-Display, dus die moet er dan nog af.
2. Zet de T-Display op de busstrips en sluit de RS485-kabel aan.
3. Steek de twee knopjes van binnenuit in het deksel, flensje naar de print.
4. Hang de bak op, leg de kabel in de gleuf en druk het deksel vast. Openen: schroevendraaier in de
   inkeping aan de rechterkant.

## Exporteren

Open het `.scad`-bestand, kies bij `part` voor `onderbak`, `deksel` of `knop`, druk op F6 en
exporteer als STL (F7).
