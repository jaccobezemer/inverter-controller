// Copyright Jacco Bezemer 2026. SPDX-License-Identifier: CERN-OHL-W-2.0 (zie hardware/LICENSE)
// Bron: https://github.com/jaccobezemer/inverter-controller

// Wandbehuizing voor de Inverter Controller (print v2, 78 x 46 mm). Maten in mm.
// Onderbak met ophanggaten + deksel met schermvenster (klikt vast) + 2 losse knopjes.
// Printbaar zonder support. RJ45-bussen en antenne zitten in de onderkant, USB-C links.
//
// x en y zoals de print van boven gezien (oorsprong linksonder), z = 0 is de achterkant (wand).
// Scherm, knoppen en USB-C: 3D-model van LilyGO (t-display-s3-full.stp). Print: inverter_controller.kicad_pcb.

part = "samen"; // [samen, open, achterkant, onderbak, deksel, knop, print, controle]

/* [Gemeten vanaf de ONDERKANT van de print] */
glas_top  = 18.5;    // omhoog: bovenkant van het schermglas (T-Display op busstrips)
sma_hart  = 4.5;     // omlaag: hart van de SMA-connector (CC1101 direct op de print)
klem_diep = 14.1;    // omlaag: schroefklem van de RS485-modules (op v1 gemeten: 15,7 - 1,6 mm print)
rj_h      = 13.6;    // hoogte van de RJ45-bus boven de print: NAMETEN
rj_voor   = 0.5;     // zoveel steekt de bus voor de printrand uit: NAMETEN (alleen voor de tekening)

/* [Behuizing] */
wand      = 2.6;
vloer     = 2.4;
dak       = 2.0;
speling   = 0.5;     // tussen print en wand
glas_vrij = 0.3;     // tussen glas en deksel
schroef   = 2.2;     // voorboorgat voor zelftappende M2,6
pas       = 0.10;    // passing tussen bak en deksel, per kant

/* [Openingen] */
usb_b     = 13;      // breed genoeg voor de kunststof stekkerbehuizing
usb_h     = 7.5;
sma_d     = 10;      // moer van de antenne (8 mm zeskant) moet erin kunnen
rj_ruim   = 0.4;     // speling rond de RJ45-bus
kop_d     = 8;       // ophanggat: schroefkop
hals_d    = 4.2;     // ophanggat: schroefdraad
knop_d    = 3.5;

/* [Hidden] */
$fn = 48;
pcb = [78, 46];
pcb_t = 1.6;
onder = max(klem_diep + 0.5, sma_hart + sma_d/2 + 0.6);   // ruimte onder de print
pb   = vloer + onder;                // onderkant print
pz   = pb + pcb_t;                   // bovenkant print
glas = pb + glas_top;
td_v = glas - 5.2;                   // voorkant van het bordje van de T-Display
td_a = td_v - 1.2;                   // achterkant daarvan
binnen = max(glas + glas_vrij, pz + rj_h + 1);   // binnenkant dak
top  = binnen + dak;
naad = pz + 4;
lip  = 3.0;  lip_t = 1.2;
gaten = [[19.5, 20.7], [58.5, 20.7], [58.5, 42.8], [19.5, 42.8]];
td   = [1.1, 32.8];                  // T-Display: USB-rand en hartlijn
rand    = 2.2;                       // rand van het glas aan de knoppenkant die niets toont
venster = [td[0] + 6.66 + 1 + rand, td[1] - 12, 47.9 - rand, 24];   // glas min 1 mm rondom, min de rand
knoppen = [[3.1, 23.5], [3.1, 41.6]];
flens_d = 4.8;
knop_z  = td_v + 1.5 + 0.4;          // 0,4 mm boven de knoppen van de T-Display
flens   = binnen - knop_z - 0.9;     // 0,9 mm slag
sma_x   = 39;
sma_z   = pb - sma_hart;
rj      = [13.95, 48.05];            // linkerkant van J1 (Meter) en J2 (SYN)
rj_b    = 15.95;
mod     = [0.3, 63.7];               // linkerkant van de RS485-modules
hang    = [[9, 23], [69, 23]];
tong    = 0.15;                      // speling van de tong naast de antennesleuf, per kant

module vlak(uit) {
    a = speling + uit;
    translate([-a, -a]) offset(1.5 + uit) offset(-1.5 - uit) square([pcb[0] + 2*a, pcb[1] + 2*a]);
}

// klikrandjes op de lip; niet bij de openingen
module klik(r) {
    o = speling + lip_t - 0.15;
    for (p = [[6, -o, 9, 0], [72, -o, 9, 0], [24, pcb[1] + o, 14, 0], [54, pcb[1] + o, 14, 0],
              [pcb[0] + o, 23, 14, 90]])
        translate([p[0], p[1], naad + 1.6]) rotate([0, 0, p[3]]) rotate([0, 90, 0])
            cylinder(r = r, h = p[2], center = true, $fn = 24);
}

module openingen() {
    // USB-C links
    translate([-6, td[1] - 0.1, td_v + 1.6]) rotate([90, 0, 90]) linear_extrude(6)
        offset(2) square([usb_b - 4, usb_h - 4], center = true);
    // RJ45-bussen onder: de hele bus past erin, ook als hij iets voor de print uitsteekt
    for (x = rj) translate([x - rj_ruim, -10, pz - 0.3]) cube([rj_b + 2*rj_ruim, 11, rj_h + rj_ruim + 0.3]);
    // schuine uitsparing onder elke bus: vingerruimte voor het lipje van de stekker (zit aan de printkant)
    for (x = rj) translate([x + rj_b/2, 0, 0]) hull() {
        translate([-6, -speling - 0.1, pz - 0.3]) cube([12, 0.1, 1]);
        translate([-6, -speling - wand - 0.1, pz - 5]) cube([12, 0.1, 6]);
    }
    // antenne onder, buitenkant afgeschuind
    translate([sma_x, 0, sma_z]) rotate([90, 0, 0]) {
        cylinder(d = sma_d, h = 10);
        translate([0, 0, speling + wand - 1]) cylinder(d1 = sma_d, d2 = sma_d + 2.02, h = 1.01);
    }
    // resetknop boven: met een paperclip
    translate([td[0] + 10.3, pcb[1] + 6, td_a - 0.9]) rotate([90, 0, 0]) cylinder(d = 2, h = 6);
}

// Sleuf boven het antennegat: de print moet met de SMA-connector recht van boven in de bak kunnen.
// De tong aan het deksel vult de sleuf weer op.
module sleuf(t) translate([sma_x - sma_d/2 + t, -speling - wand, sma_z]) cube([sma_d - 2*t, wand, naad - sma_z + 0.01]);
module onderstrook(z0, h) translate([13, -10, z0]) cube([rj[1] + rj_b + 1 - 13, 11, h]);

module onderbak() {
    difference() {
        union() {
            difference() {
                union() {
                    linear_extrude(naad) vlak(wand);
                    linear_extrude(naad + lip) vlak(lip_t);
                    klik(0.7);
                }
                translate([0, 0, vloer]) linear_extrude(100) vlak(0);
            }
            // poten, met een tussenschot vast aan de bovenwand
            for (g = gaten) translate([g[0], g[1], 1]) cylinder(d = 6, h = pb - 1);
            for (x = [19.5, 58.5]) {
                translate([x - 1.2, 20.7, 1]) cube([2.4, pcb[1] - 20.7 + 1, pb - 4]);
                translate([x - 3, 42.8, 1]) cube([6, pcb[1] - 42.8 + 1, pb - 1]);
            }
            // richel onder de printrand bij de RJ45-bussen, tegen het wrikken van de stekkers
            for (x = [17, 51]) hull() {
                translate([x, -1, pb - 1.2]) cube([10, 2.2, 1.2]);
                translate([x, -1, pb - 4]) cube([10, 0.5, 1]);
            }
        }
        for (g = gaten) translate([g[0], g[1], pb - 7.5]) cylinder(d = schroef, h = 20);
        openingen();
        onderstrook(naad, lip + 1);            // geen lip tussen de RJ45-openingen
        translate([sma_x - sma_d/2, -5, sma_z]) cube([sma_d, 6, 30]);
        // ophanggaten: kop in het midden, hals naar boven en naar beneden
        for (h = hang) translate([h[0], h[1], -1]) linear_extrude(vloer + 2) {
            circle(d = kop_d);
            hull() for (s = [-8, 8]) translate([0, s]) circle(d = hals_d);
        }
    }
}

module deksel() {
    difference() {
        union() {
            translate([0, 0, naad]) linear_extrude(top - naad) vlak(wand);
            sleuf(tong);
        }
        translate([0, 0, naad - 1]) linear_extrude(binnen - naad + 1) vlak(0);
        difference() {
            translate([0, 0, naad - 1]) linear_extrude(lip + 1.2) vlak(lip_t + pas);
            onderstrook(naad - 2, lip + 4);
        }
        klik(0.75);
        openingen();
        // schermvenster, schuin naar buiten
        translate([venster[0], venster[1], binnen - 1]) cube([venster[2], venster[3], 5]);
        hull() {
            translate([venster[0], venster[1], binnen + 0.6]) cube([venster[2], venster[3], 0.01]);
            translate([venster[0] - 1.4, venster[1] - 1.4, top + 0.01]) cube([venster[2] + 2.8, venster[3] + 2.8, 0.01]);
        }
        for (k = knoppen) translate([k[0], k[1], binnen - 1]) cylinder(d = knop_d + 0.4, h = 5);
        // ventilatie rechts van het scherm, opschriften eronder
        for (i = [0:3]) translate([65 + i*3, 24, binnen - 1])
            linear_extrude(dak + 2) hull() { circle(0.8); translate([0, 14]) circle(0.8); }
        translate([pcb[0]/2, 12.5, top - 0.4]) linear_extrude(1)
            text("Inverter Controller", size = 5, halign = "center", valign = "center", font = "Liberation Sans:style=Bold");
        for (i = [0, 1]) translate([rj[i] + rj_b/2, 2.5, top - 0.4]) linear_extrude(1)
            text(["METER", "SYN"][i], size = 3.5, halign = "center", valign = "center", font = "Liberation Sans:style=Bold");
        // inkeping om het deksel open te wippen
        translate([pcb[0] + speling + wand - 0.8, 33, naad - 0.01]) cube([3, 6, 1.2]);
    }
}

// Los knopje (2x): van binnenuit in het deksel steken, het flensje houdt hem binnen.
module knop() {
    h = top + 1 - knop_z;
    cylinder(d = flens_d, h = flens);
    cylinder(d = knop_d, h = h - 0.4);
    translate([0, 0, h - 0.4]) cylinder(d1 = knop_d, d2 = knop_d - 0.8, h = 0.4);
}
module knoppen_() for (k = knoppen) translate([k[0], k[1], knop_z]) knop();

// Print met onderdelen (vereenvoudigd)
module print_() {
    color("green") difference() {
        translate([0, 0, pb]) cube([pcb[0], pcb[1], pcb_t]);
        for (g = gaten) translate([g[0], g[1], 0]) cylinder(d = 2.9, h = 60);
    }
    color("silver") for (g = gaten) translate([g[0], g[1], pz]) cylinder(d = 4, h = 2);
    // T-Display S3
    translate([td[0], td[1], 0]) {
        color("darkgreen") translate([0, -12.75, td_a]) cube([60.78, 25.5, 1.2]);
        color("white") translate([4.58, -12.75, td_v + 0.35]) cube([56.2, 25.5, 4.75]);
        color("black") translate([6.66, -12.97, td_v + 3.7]) cube([49.87, 25.94, 1.5]);
        color("silver") translate([-1.2, -4.6, td_v]) cube([7.5, 9, 3.16]);
        color("silver") for (y = [-9.29, 8.81]) translate([0.64, y - 2.1, td_v]) cube([3.35, 4.2, 1.5]);
        color("silver") translate([8, 9.92, td_a - 1.8]) cube([4.6, 3.42, 1.8]);
        color("dimgray") for (y = [-12.7, 10.16]) translate([22.7, y, pz]) cube([30.5, 2.54, td_a - pz]);
    }
    // CC1101 aan de onderkant, SMA helemaal buiten de print
    color("royalblue") translate([31.5, 0, sma_z - 0.4]) cube([15, 30, 1.2]);
    color("dimgray") translate([33.9, 24.6, sma_z - 3.3]) cube([10.2, 5.1, sma_hart + 3.3]);
    color("gold") translate([sma_x, 0, sma_z]) rotate([90, 0, 0]) cylinder(d = 6.35, h = 9.6);
    // RS485-modules aan de onderkant, schroefklem bij de onderrand
    for (x = mod) {
        color("steelblue") translate([x, 0.75, pb - 4.1]) cube([14, 44.5, 1.6]);
        color("dimgray") for (y = [0.75, 42.7]) translate([x + 1.9, y, pb - 2.5]) cube([10.2, 2.5, 2.5]);
        color("limegreen") translate([x + 2, 3, pb - klem_diep]) cube([10, 8, klem_diep - 4.1]);
    }
    // RJ45-bussen
    for (x = rj) {
        color("silver") translate([x, -rj_voor, pz]) difference() {
            cube([rj_b, 17.5 + rj_voor, rj_h]);
            translate([2.1, -1, 4]) cube([11.8, 12, 8]);
            translate([5, -1, 1.5]) cube([6, 12, 8]);
        }
        color("silver") translate([x + 3.5, 12.9, pb - 2]) cube([9, 3.6, 2]);
        color("black") for (i = [2.28, 13.71]) translate([x + i, 7.05, pb - 2]) cylinder(d = 3.2, h = 2);
    }
}

// Moet leeg zijn. stap: 1 print in bak, 2 print in deksel, 3 bak in deksel,
// 4 print recht van boven in de bak, 5 deksel recht van boven op de print
stap = 1;
module controle() {
    if (stap == 1) intersection() { onderbak(); print_(); }
    if (stap == 2) intersection() { deksel(); print_(); }
    if (stap == 3) intersection() { onderbak(); deksel(); }
    if (stap == 4) intersection() { onderbak(); for (z = [1:3:28]) translate([0, 0, z]) print_(); }
    if (stap == 5) intersection() { print_(); for (z = [1:3:28]) translate([0, 0, z]) deksel(); }
}

if (part == "onderbak") onderbak();
else if (part == "deksel") translate([0, pcb[1], top]) rotate([180, 0, 0]) deksel();
else if (part == "knop") knop();
else if (part == "print") print_();
else if (part == "controle") controle();
else if (part == "achterkant") { color("gainsboro") { onderbak(); deksel(); } print_(); }
else if (part == "open") {
    color("gainsboro") onderbak(); print_();
    translate([0, 0, 40]) { color("gainsboro") deksel(); color("orange") knoppen_(); }
}
else { color("gainsboro") { onderbak(); deksel(); } print_(); color("orange") knoppen_(); }
