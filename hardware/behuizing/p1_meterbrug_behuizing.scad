// Copyright Jacco Bezemer 2026. SPDX-License-Identifier: CERN-OHL-W-2.0 (zie hardware/LICENSE)
// Bron: https://github.com/jaccobezemer/inverter-controller

// Wandbehuizing voor de P1-meterbrug (print v1, 64 x 43,5 mm). Maten in mm.
// Onderbak met ophanggaten + deksel met schermvenster (klikt vast) + 2 losse knopjes.
// Printbaar zonder support.
//
// x en y zoals de print van boven gezien (oorsprong linksonder), z = 0 is de achterkant (wand).
// Scherm, knoppen en USB-C: 3D-model van LilyGO (t-display-s3-full.stp). Print: p1_meterbrug.kicad_pcb.

part = "samen"; // [samen, open, achterkant, onderbak, deksel, knop, print]

/* [Gemeten vanaf de ONDERKANT van de print] */
glas_top  = 18.5;    // omhoog: bovenkant van het schermglas (T-Display op busstrips)
sma_hart  = 4.5;     // omlaag: hart van de SMA-connector (CC1101 direct op de print)
klem_top  = 15.7;    // omhoog: bovenkant schroefklem van de RS485-module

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
sma_d     = 12;      // de voet van de antenne moet erdoor
kabel_d   = 6;       // RS485-kabel
kop_d     = 8;       // ophanggat: schroefkop
hals_d    = 4.2;     // ophanggat: schroefdraad
knop_d    = 3.5;

/* [Hidden] */
$fn = 48;
pcb = [64, 43.5];
pcb_t = 1.6;
onder = max(8, sma_hart + sma_d/2 + 0.6);   // ruimte onder de print
pb   = vloer + onder;                // onderkant print
pz   = pb + pcb_t;                   // bovenkant print
glas = pb + glas_top;
td_v = glas - 5.2;                   // voorkant van het bordje van de T-Display
td_a = td_v - 1.2;                   // achterkant daarvan
binnen = max(glas + glas_vrij, pb + klem_top + 0.5);   // binnenkant dak
top  = binnen + dak;
naad = pz + 4;
lip  = 3.0;  lip_t = 1.2;
gaten = [[3, 3], [61, 3], [61, 40.5], [3, 40.5]];
td   = [1.1, 30.3];                  // T-Display: USB-rand en hartlijn
rand    = 2.2;                       // rand van het glas aan de knoppenkant die niets toont
venster = [td[0] + 6.66 + 1 + rand, td[1] - 12, 47.9 - rand, 24];   // glas min 1 mm rondom, min de rand
knoppen = [[3.1, 21.0], [3.1, 39.1]];
flens_d = 4.8;
knop_z  = td_v + 1.5 + 0.4;          // 0,4 mm boven de knoppen van de T-Display
flens   = binnen - knop_z - 0.9;     // 0,9 mm slag
sma_x   = 32;
sma_z   = pb - sma_hart;
kabel_y = 8;
hang    = [[12, 21.75], [52, 21.75]];

module vlak(uit) {
    a = speling + uit;
    translate([-a, -a]) offset(1.5 + uit) offset(-1.5 - uit) square([pcb[0] + 2*a, pcb[1] + 2*a]);
}

// klikrandjes op de lip; niet bij de openingen
module klik(r) {
    o = speling + lip_t - 0.15;
    for (p = [[14, -o, 14, 0], [50, -o, 14, 0], [22, pcb[1] + o, 14, 0], [48, pcb[1] + o, 14, 0],
              [pcb[0] + o, 21.75, 14, 90]])
        translate([p[0], p[1], naad + 1.6]) rotate([0, 0, p[3]]) rotate([0, 90, 0])
            cylinder(r = r, h = p[2], center = true, $fn = 24);
}

module openingen() {
    // USB-C links
    translate([-6, td[1] - 0.1, td_v + 1.6]) rotate([90, 0, 90]) linear_extrude(6)
        offset(2) square([usb_b - 4, usb_h - 4], center = true);
    // RS485-kabel links, half in de bak en half in het deksel
    translate([-6, kabel_y, naad]) rotate([0, 90, 0]) cylinder(d = kabel_d, h = 6);
    // antenne onder, buitenkant afgeschuind
    translate([sma_x, 0, sma_z]) rotate([90, 0, 0]) {
        cylinder(d = sma_d, h = 10);
        translate([0, 0, speling + wand - 1]) cylinder(d1 = sma_d, d2 = sma_d + 2.02, h = 1.01);
    }
    // resetknop boven: met een paperclip
    translate([td[0] + 10.3, pcb[1] + 6, td_a - 0.9]) rotate([90, 0, 0]) cylinder(d = 2, h = 6);
}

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
            // poten, vast aan de hoek voor stevigheid
            intersection() {
                linear_extrude(pb) vlak(1);
                for (g = gaten) hull() {
                    translate([g[0], g[1], 1]) cylinder(d = 5.6, h = pb - 1);
                    translate([g[0] < 30 ? -1 : pcb[0] + 1, g[1] < 20 ? -1 : pcb[1] + 1, 1]) cylinder(d = 5.6, h = pb - 1);
                }
            }
        }
        for (g = gaten) translate([g[0], g[1], pb - 7.5]) cylinder(d = schroef, h = 20);
        openingen();
        // gleuf in de lip, zodat je de kabel erin kunt leggen
        translate([-2, kabel_y - kabel_d/2, naad]) cube([3, kabel_d, lip + 1]);
        // ophanggaten: kop in het midden, hals naar boven en naar beneden
        for (h = hang) translate([h[0], h[1], -1]) linear_extrude(vloer + 2) {
            circle(d = kop_d);
            hull() for (s = [-8, 8]) translate([0, s]) circle(d = hals_d);
        }
    }
}

module deksel() {
    difference() {
        translate([0, 0, naad]) linear_extrude(top - naad) vlak(wand);
        translate([0, 0, naad - 1]) linear_extrude(binnen - naad + 1) vlak(0);
        translate([0, 0, naad - 1]) linear_extrude(lip + 1.2) vlak(lip_t + pas);
        klik(0.75);
        openingen();
        // schermvenster, schuin naar buiten
        translate([venster[0], venster[1], binnen - 1]) cube([venster[2], venster[3], 5]);
        hull() {
            translate([venster[0], venster[1], binnen + 0.6]) cube([venster[2], venster[3], 0.01]);
            translate([venster[0] - 1.4, venster[1] - 1.4, top + 0.01]) cube([venster[2] + 2.8, venster[3] + 2.8, 0.01]);
        }
        for (k = knoppen) translate([k[0], k[1], binnen - 1]) cylinder(d = knop_d + 0.4, h = 5);
        // ventilatie en opschrift in de strook naast het scherm
        for (i = [0:4]) translate([46 + i*3, 3.5, binnen - 1])
            linear_extrude(dak + 2) hull() { circle(0.8); translate([0, 8]) circle(0.8); }
        translate([4, 7.5, top - 0.4]) linear_extrude(1)
            text("P1-meterbrug", size = 4, valign = "center", font = "Liberation Sans:style=Bold");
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
    // CC1101 aan de onderkant
    color("royalblue") translate([24.5, 9.5, sma_z - 0.4]) cube([15, 30, 1.2]);
    color("dimgray") translate([26.9, 34.1, sma_z - 3.3]) cube([10.2, 5.1, sma_hart + 3.3]);
    color("gold") translate([sma_x, 9.5, sma_z]) rotate([90, 0, 0]) cylinder(d = 6.35, h = 9.6);
    // RS485-module
    color("steelblue") translate([11.75, 1, pz + 2.5]) cube([44.5, 14, 1.6]);
    color("limegreen") translate([14, 3, pz + 4.1]) cube([8, 10, klem_top - 5.7]);
}

if (part == "onderbak") onderbak();
else if (part == "deksel") translate([0, pcb[1], top]) rotate([180, 0, 0]) deksel();
else if (part == "knop") knop();
else if (part == "print") print_();
else if (part == "achterkant") { color("gainsboro") { onderbak(); deksel(); } print_(); }
else if (part == "open") {
    color("gainsboro") onderbak(); print_();
    translate([0, 0, 35]) { color("gainsboro") deksel(); color("orange") knoppen_(); }
}
else { color("gainsboro") { onderbak(); deksel(); } print_(); color("orange") knoppen_(); }
