// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "settings.h"

#include "sdkconfig.h"

emu_settings_t g_set;

// ------------------------------------------------------------------ defaults (menuconfig)
#ifdef CONFIG_EMU_LINK_ESPNOW
#define DEF_LINK 1
#else
#define DEF_LINK 0
#endif
#ifdef CONFIG_EMU_ESPNOW_NO_WIFI
#define DEF_STANDALONE 1
#else
#define DEF_STANDALONE 0
#endif
#ifdef CONFIG_EMU_MAINT_AP
#define DEF_MAINT_AP 1
#else
#define DEF_MAINT_AP 0
#endif
#ifdef CONFIG_EMU_RADIO_CC1101
#define DEF_RADIO 1
#else
#define DEF_RADIO 0
#endif
#if defined(CONFIG_EMU_RADIO_DRATE_9K6)
#define DEF_DRATE 2
#elif defined(CONFIG_EMU_RADIO_DRATE_19K2)
#define DEF_DRATE 1
#else
#define DEF_DRATE 0
#endif
#ifdef CONFIG_P1_REQUIRE_CRC
#define DEF_CRC 1
#else
#define DEF_CRC 0
#endif
#ifdef CONFIG_SDM_MODEL_THREE
#define DEF_MODEL 1
#else
#define DEF_MODEL 0
#endif
#ifdef CONFIG_SDM_INVERT_SIGN
#define DEF_INVERT 1
#else
#define DEF_INVERT 0
#endif
#ifdef CONFIG_DISPLAY_ROTATE_180
#define DEF_ROTATE 1
#else
#define DEF_ROTATE 0
#endif

static const char *const OPT_LINK[] = {"WiFi-netwerk (UDP)", "ESP-NOW (versleuteld)", NULL};
static const char *const OPT_DRATE[] = {"38,4 kbps (bandbreedte 101 kHz)", "19,2 kbps (~2 dB gevoeliger)",
                                        "9,6 kbps (~4 dB gevoeliger)", NULL};
static const char *const OPT_MODEL[] = {"1-fase meter (SDM120/SDM230): totaal van alle fasen als één waarde",
                                        "3-fase meter (SDM630): elke fase apart", NULL};

static const char *const OPT_INV[] = {"Poort SYN, pin 3 (A) en 6 (B)", "Poort RS485, pin 1 (A) en 2 (B): VPP-protocol", NULL};

#define G_NET   "Netwerk"
#define G_P1    "P1-ontvangst"
#define G_METER "Meter naar de omvormer"
#define G_CTL   "Regeling"
#define G_INV   "Omvormer uitlezen"
#define G_DISP  "Scherm"

static const cfg_field_t FIELDS[] = {
    {.key = "host", .type = CFG_STR, .ptr = g_set.hostname, .def_s = CONFIG_EMU_HOSTNAME, .max = 31,
     .flags = CFG_F_HOSTNAME, .group = G_NET, .label = "Hostnaam",
     .help = "Bereikbaar als <hostnaam>.local; ook de naam van het onderhouds-AP."},
    {.key = "radio", .type = CFG_BOOL, .ptr = &g_set.radio, .def = DEF_RADIO, .group = G_P1,
     .label = "Radio (CC1101, 434 MHz)",
     .help = "Heeft voorrang. Levert de radio 3 s niets, dan neemt de WiFi-route het over."},
    {.key = "drate", .type = CFG_SEL, .ptr = &g_set.drate, .def = DEF_DRATE, .opts = OPT_DRATE, .group = G_P1,
     .flags = CFG_F_SUB, .label = "Datasnelheid (gelijk aan de P1 Transmitter)", .show = "radio=1",
     .help = "Lager = meer bereik, langere zendtijd per pakket (limiet 10 % in de 433 MHz-band)."},
    {.key = "rdiag", .type = CFG_BOOL, .ptr = &g_set.radio_diag, .def = 0, .group = G_P1,
     .flags = CFG_F_LIVE | CFG_F_SUB, .label = "Radio-diagnose", .show = "radio=1",
     .help = "Werkt direct. Extra metingen op de statuspagina: frequentiefout, LQI, stiltes, door de chip "
             "weggegooide pakketten, en elke minuut een controle of de CC1101 zijn instellingen nog heeft "
             "(zo niet: opnieuw instellen en tellen). Alleen aanzetten om een probleem te zoeken."},
    {.key = "link", .type = CFG_SEL, .ptr = &g_set.link, .def = DEF_LINK, .opts = OPT_LINK, .group = G_P1,
     .flags = CFG_F_RADIO,
     .label = "WiFi-route (gelijk aan de P1 Transmitter): reserve, of de enige route als de radio uit staat"},
    {.key = "sa", .type = CFG_BOOL, .ptr = &g_set.standalone, .def = DEF_STANDALONE, .group = G_P1,
     .flags = CFG_F_SUB, .label = "Zonder WiFi-verbinding (vast kanaal)", .show = "link=1",
     .help = "Niet met het accesspoint verbinden. Zender en controller op hetzelfde vaste kanaal. "
             "De webpagina is dan alleen bereikbaar via het onderhouds-AP."},
    {.key = "chan", .type = CFG_INT, .ptr = &g_set.channel, .def = CONFIG_EMU_ESPNOW_CHANNEL, .min = 1, .max = 13,
     .group = G_P1, .flags = CFG_F_SUB, .label = "ESP-NOW-kanaal (gelijk aan de P1 Transmitter)", .show = "link=1&sa=1"},
    {.key = "ap", .type = CFG_BOOL, .ptr = &g_set.maint_ap, .def = DEF_MAINT_AP, .group = G_P1,
     .flags = CFG_F_SUB, .label = "Onderhouds-AP altijd aan", .show = "link=1&sa=1",
     .help = "Uit: de BOOT-knop (GPIO0) zet het open netwerk <hostnaam> aan, 30 minuten lang. "
             "Webpagina dan op http://192.168.4.1."},
    {.key = "udp_port", .type = CFG_INT, .ptr = &g_set.udp_port, .def = CONFIG_P1_UDP_PORT, .min = 1, .max = 65535,
     .group = G_P1, .flags = CFG_F_SUB, .label = "UDP-poort", .show = "link=0"},
    {.key = "mdns", .type = CFG_STR, .ptr = g_set.mdns_service, .def_s = CONFIG_P1_MDNS_SERVICE, .max = 23,
     .flags = CFG_F_NONEMPTY | CFG_F_SUB, .group = G_P1, .label = "mDNS-servicetype (gelijk aan de P1 Transmitter)",
     .show = "link=0"},
    {.key = "crc", .type = CFG_BOOL, .ptr = &g_set.require_crc, .def = DEF_CRC, .group = G_P1,
     .flags = CFG_F_SUB, .label = "Alleen telegrammen met geldige CRC (DSMR 4/5)", .show = "link=0"},
    {.key = "stale", .type = CFG_INT, .ptr = &g_set.stale_ms, .def = CONFIG_P1_STALE_MS, .min = 1000, .max = 60000,
     .group = G_P1, .label = "Max. leeftijd P1-data (ms)",
     .help = "Daarna krijgt de omvormer 6000 W afname te zien, zodat hij voluit levert."
             " De statuspagina en het scherm tonen dan streepjes."},
    {.key = "model", .type = CFG_SEL, .ptr = &g_set.model, .def = DEF_MODEL, .opts = OPT_MODEL, .group = G_METER,
     .label = "Na te bootsen meter"},
    {.key = "addr", .type = CFG_INT, .ptr = &g_set.slave_addr, .def = CONFIG_SDM_SLAVE_ADDR, .min = 1, .max = 247,
     .group = G_METER, .label = "Modbus slave-adres"},
    {.key = "baud", .type = CFG_INT, .ptr = &g_set.baud, .def = CONFIG_SDM_BAUD, .min = 1200, .max = 115200,
     .group = G_METER, .label = "RS485-baudrate"},
    {.key = "invert", .type = CFG_BOOL, .ptr = &g_set.invert_sign, .def = DEF_INVERT, .group = G_METER,
     .label = "Teken omkeren (normaal: + = afname van het net)"},
    {.key = "offset", .type = CFG_INT, .ptr = &g_set.offset_w, .def = CONFIG_SDM_OFFSET_W, .min = -500, .max = 500,
     .group = G_METER, .label = "Offset op netto vermogen (W)",
     .help = "Positief = de omvormer knijpt iets meer af (kleine afnamemarge). Telt niet mee als de regeling "
             "hieronder aan staat."},
    {.key = "ctl", .type = CFG_BOOL, .ptr = &g_set.ctl, .def = 0, .group = G_CTL, .flags = CFG_F_LIVE,
     .label = "Omvormer pas knijpen als de Sessy het niet meer opneemt",
     .help = "Werkt direct. Zet Exportlimit op de omvormer dan op Meter en 0 %. Zolang de Sessy kan laden, ziet "
             "de omvormer altijd verbruik en levert hij voluit. Pas als de Sessy vol is of op zijn maximum laadt, "
             "krijgt hij de echte waarde. Antwoordt de Sessy niet, dan ook. Uit: altijd de echte waarde."},
    {.key = "ses_host", .type = CFG_STR, .ptr = g_set.sessy_host, .def_s = "", .max = 63, .group = G_CTL,
     .flags = CFG_F_SUB, .label = "IP-adres van de Sessy (mag leeg blijven)", .show = "ctl=1",
     .help = "Leeg = de batterij wordt zelf op het netwerk gezocht. Alleen invullen als dat niet lukt: het adres "
             "van de batterij, niet van de P1-meter van Sessy."},
    {.key = "ses_user", .type = CFG_STR, .ptr = g_set.sessy_user, .def_s = "", .max = 32, .group = G_CTL,
     .flags = CFG_F_SUB, .label = "Gebruikersnaam (sticker op de Sessy)", .show = "ctl=1"},
    {.key = "ses_pass", .type = CFG_STR, .ptr = g_set.sessy_pass, .def_s = "", .max = 64, .group = G_CTL,
     .flags = CFG_F_SUB | CFG_F_SECRET, .label = "Wachtwoord (sticker op de Sessy)", .show = "ctl=1"},
    {.key = "ses_max", .type = CFG_INT, .ptr = &g_set.sessy_max, .def = 2200, .min = 400, .max = 10000,
     .group = G_CTL, .flags = CFG_F_SUB, .label = "Maximaal laadvermogen (W), reserve", .show = "ctl=1",
     .help = "Wordt elke minuut uit de Sessy gelezen. Deze waarde geldt alleen als dat niet lukt; op de "
             "statuspagina staat welke gebruikt wordt."},
    {.key = "ctl_mrg", .type = CFG_INT, .ptr = &g_set.ctl_margin, .def = 50, .min = 0, .max = 200, .group = G_CTL,
     .flags = CFG_F_SUB | CFG_F_SLIDER | CFG_F_LIVE, .label = "Teruglevering die overblijft tijdens knijpen (W)",
     .show = "ctl=1",
     .help = "Werkt direct. Hierdoor blijft de Sessy op zijn maximum laden. Met 0 gaan de Sessy en de omvormer "
             "weer tegelijk op nul regelen."},
    {.key = "ctl_gain", .type = CFG_INT, .ptr = &g_set.ctl_gain, .def = 25, .min = 5, .max = 100, .group = G_CTL,
     .flags = CFG_F_SUB | CFG_F_SLIDER | CFG_F_LIVE, .label = "Reactie van de omvormer (%)", .show = "ctl=1",
     .help = "Werkt direct. Lager = rustiger, hoger = sneller. Schommelt het vermogen tijdens knijpen, zet hem lager."},
    {.key = "inv", .type = CFG_BOOL, .ptr = &g_set.inv, .def = 0, .group = G_INV,
     .label = "Omvormer uitlezen (tweede RS485-module)",
     .help = "Alleen lezen, er wordt niets naar de omvormer geschreven. Staat los van de meter hierboven."},
    {.key = "inv_proto", .type = CFG_SEL, .ptr = &g_set.inv_proto, .def = 0, .opts = OPT_INV, .group = G_INV,
     .flags = CFG_F_SUB, .label = "Aangesloten op de omvormer", .show = "inv=1",
     .help = "Bepaalt welke registers gelezen worden. SYN is de poort voor uitlezen door derden."},
    {.key = "inv_addr", .type = CFG_INT, .ptr = &g_set.inv_addr, .def = 1, .min = 1, .max = 247, .group = G_INV,
     .flags = CFG_F_SUB, .label = "COM-adres van de omvormer", .show = "inv=1",
     .help = "Staat in het menu van de omvormer, standaard 1."},
    {.key = "inv_baud", .type = CFG_INT, .ptr = &g_set.inv_baud, .def = 9600, .min = 1200, .max = 115200,
     .group = G_INV, .flags = CFG_F_SUB, .label = "Baudrate", .show = "inv=1"},
    {.key = "inv_int", .type = CFG_INT, .ptr = &g_set.inv_interval, .def = 5, .min = 3, .max = 300, .group = G_INV,
     .flags = CFG_F_SUB, .label = "Uitlezen elke (s)", .show = "inv=1"},
    {.key = "mqtt", .type = CFG_BOOL, .ptr = &g_set.mqtt, .def = 0, .group = G_INV,
     .flags = CFG_F_SUB, .label = "Naar Home Assistant sturen (MQTT)", .show = "inv=1",
     .help = "De sensoren verschijnen vanzelf in Home Assistant. Er is een WiFi-verbinding voor nodig."},
    {.key = "mq_host", .type = CFG_STR, .ptr = g_set.mqtt_host, .def_s = "", .max = 63, .group = G_INV,
     .flags = CFG_F_SUB, .label = "IP-adres van de MQTT-broker", .show = "mqtt=1",
     .help = "Een naam die op .local eindigt werkt hier niet."},
    {.key = "mq_port", .type = CFG_INT, .ptr = &g_set.mqtt_port, .def = 1883, .min = 1, .max = 65535,
     .group = G_INV, .flags = CFG_F_SUB, .label = "MQTT-poort", .show = "mqtt=1"},
    {.key = "mq_user", .type = CFG_STR, .ptr = g_set.mqtt_user, .def_s = "", .max = 32, .group = G_INV,
     .flags = CFG_F_SUB, .label = "MQTT-gebruikersnaam", .show = "mqtt=1",
     .help = "Leeg = zonder aanmelden."},
    {.key = "mq_pass", .type = CFG_STR, .ptr = g_set.mqtt_pass, .def_s = "", .max = 64, .group = G_INV,
     .flags = CFG_F_SUB | CFG_F_SECRET, .label = "MQTT-wachtwoord", .show = "mqtt=1"},
    {.key = "bl", .type = CFG_INT, .ptr = &g_set.backlight, .def = CONFIG_DISPLAY_BACKLIGHT_PCT, .min = 1, .max = 100,
     .flags = CFG_F_SLIDER | CFG_F_LIVE, .group = G_DISP, .label = "Helderheid (%)",
     .help = "Werkt direct, zonder herstart. Het scherm kent 16 standen: elke ~6 % is een stap."},
    {.key = "rot", .type = CFG_BOOL, .ptr = &g_set.rotate, .def = DEF_ROTATE, .group = G_DISP,
     .label = "Beeld 180 graden draaien"},
};

const cfg_table_t g_set_table = {.ns = "cfg", .f = FIELDS, .n = sizeof(FIELDS) / sizeof(FIELDS[0])};

void settings_load(void)
{
    cfg_load(&g_set_table);
}
