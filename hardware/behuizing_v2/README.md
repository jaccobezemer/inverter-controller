# Behuizing Inverter Controller, print v2 (OpenSCAD)

![Behuizing geopend](voorbeeld.png)

Wandbehuizing voor print v2 (78 × 46 mm): onderbak, klikdeksel met schermvenster en twee losse
knopjes. Buitenmaat 84,2 × 52,2 × 37,8 mm, zonder antenne. Nog niet geprint of gepast.
De behuizing voor print v1 staat in [`../behuizing`](../behuizing/README.md).

| Bestand | Wat |
|---|---|
| `inverter_controller_v2_behuizing.scad` | het ontwerp; alle maten staan bovenin |
| `onderbak.stl`, `deksel.stl`, `knop.stl` | printklaar, liggen al goed (knop 2x printen) |
| `voorbeeld.png` | afbeelding |

## Eerst nameten

Pas deze maten zo nodig aan in het `.scad`-bestand en exporteer opnieuw. Hoogtes zijn vanaf de
**onderkant van de print**, behalve `rj_h`.

| Variabele | Nu | Wat | Bron |
|---|---|---|---|
| `rj_h` | 13,6 mm | hoogte van de RJ45-bus boven de print | **aanname**, bus nog niet gemeten |
| `rj_ruim` | 0,4 mm | speling rond de bus (breedte 15,95 mm uit de KiCad-footprint) | **aanname** |
| `klem_diep` | 14,1 mm | hoe ver de RS485-module met schroefklem omlaag steekt | gemeten op v1, daar bovenop de print |
| `glas_top` | 18,5 mm | omhoog tot de bovenkant van het schermglas | gemeten op v1 |
| `sma_hart` | 4,5 mm | omlaag tot het hart van de SMA-connector | gemeten op v1 |

De bus mag tot 2,6 mm voor de printrand uitsteken: de hele bus past in de opening. Print de behuizing
pas als `rj_h` en de breedte kloppen.

## Openingen

- **Onder:** RJ45 Meter (links), antenne (midden) en RJ45 SYN (rechts). Onder elke RJ45-opening zit een
  schuine uitsparing om het lipje van de stekker in te drukken.
- **Links:** USB-C. **Boven:** gaatje van 2 mm voor de resetknop (paperclip).
- **Voor:** schermvenster, twee knopjes en ventilatie.

De SMA-connector steekt 9,6 mm buiten de print en gaat door de wand naar buiten (6,5 mm). Boven het
antennegat zit daarom een sleuf in de bak; een tong aan het deksel sluit die af. Het gat is 10 mm,
zodat de moer van de antenne erin past.

## Ophangen

Twee schroeven met een kop van hoogstens 7,5 mm, horizontaal **60 mm** uit elkaar. Laat de kop 3 mm uit
de muur steken. De ophanggaten werken in beide richtingen. Hangt de kast ondersteboven (kabels en antenne
omhoog), draai het scherm dan 180° via de instellingenpagina.

## Printen

- Geen support nodig. Laaghoogte 0,2 mm, 3 wandlijnen, 15-20 % vulling, bij voorkeur PETG.
- Onderbak met de achterkant op het bed, deksel met de voorkant op het bed, knopje 2x.
- Sluit het deksel te strak of te los, verander dan `pas` (nu 0,10 mm per kant). Voor de tong is dat
  `tong` (0,15 mm per kant).

## In elkaar zetten

1. Leg de print zonder T-Display recht van boven in de bak, de antenne in de sleuf. Schroef hem vast met
   4 zelftappende schroeven M2,6 × 6 mm.
2. Zet de T-Display op de busstrips.
3. Steek de twee knopjes van binnenuit in het deksel, flensje naar de print.
4. Hang de bak op en druk het deksel vast, de tong in de antennesleuf. Openen: schroevendraaier in de
   inkeping aan de rechterkant.
5. Schroef de antenne erop en steek de kabels in.

De printrand rust bij de RJ45-bussen op twee richels, zodat de print niet doorbuigt bij het insteken.

## Exporteren

Open het `.scad`-bestand, kies bij `part` voor `onderbak`, `deksel` of `knop`, druk op F6 en exporteer als
STL (F7). Met `part = "controle"` en `stap` 1 t/m 5 controleer je op botsingen: het resultaat moet leeg
zijn (bij stap 1 en 3 blijven alleen raakvlakken zonder dikte over).
