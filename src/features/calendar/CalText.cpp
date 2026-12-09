// CalText.cpp — see CalText.h.
#include "CalText.h"
#include "Utf8Font.h"
#include <pgmspace.h>
#include <string.h>

// Order: CalWord. Weekdays Sunday first, as struct tm counts them.
static const char kEn[] PROGMEM =
  "Today|Tomorrow|Now|in|all day|No upcoming events|Calendar unavailable|"
  "Waiting for the clock|Set the address in the web page|Loading calendar|"
  "Sun|Mon|Tue|Wed|Thu|Fri|Sat|"
  "Jan|Feb|Mar|Apr|May|Jun|Jul|Aug|Sep|Oct|Nov|Dec";
static const char kPt[] PROGMEM =
  "Hoje|Amanha|Agora|em|o dia todo|Nenhum evento|Agenda indisponível|"
  "Aguardando o relógio|Defina o endereço na página web|Carregando a agenda|"
  "Dom|Seg|Ter|Qua|Qui|Sex|Sáb|"
  "Jan|Fev|Mar|Abr|Mai|Jun|Jul|Ago|Set|Out|Nov|Dez";
static const char kEs[] PROGMEM =
  "Hoy|Mañana|Ahora|en|todo el día|No hay eventos|Calendario no disponible|"
  "Esperando la hora|Indica la URL en la página web|Cargando el calendario|"
  "Dom|Lun|Mar|Mié|Jue|Vie|Sáb|"
  "Ene|Feb|Mar|Abr|May|Jun|Jul|Ago|Sep|Oct|Nov|Dic";
static const char kFr[] PROGMEM =
  "Aujourd'hui|Demain|En cours|dans|toute la journée|Aucun événement à venir|Agenda indisponible|"
  "En attente de l'heure|Indiquez l'adresse dans la page web|Chargement de l'agenda|"
  "Dim|Lun|Mar|Mer|Jeu|Ven|Sam|"
  "Janv|Févr|Mars|Avr|Mai|Juin|Juil|Août|Sept|Oct|Nov|Déc";
static const char kDe[] PROGMEM =
  "Heute|Morgen|Jetzt|in|ganztägig|Keine Termine|Kalender nicht verfügbar|"
  "Warte auf die Uhrzeit|Adresse auf der Webseite eintragen|Kalender wird geladen|"
  "So|Mo|Di|Mi|Do|Fr|Sa|"
  "Jan|Feb|Mär|Apr|Mai|Jun|Jul|Aug|Sep|Okt|Nov|Dez";
static const char kIt[] PROGMEM =
  "Oggi|Domani|Adesso|tra|tutto il giorno|Nessun evento|Calendario non disponibile|"
  "In attesa dell'ora|Imposta l'URL nella pagina web|Caricamento del calendario|"
  "Dom|Lun|Mar|Mer|Gio|Ven|Sab|"
  "Gen|Feb|Mar|Apr|Mag|Giu|Lug|Ago|Set|Ott|Nov|Dic";

static const char* langTable(uint8_t lang) {
  // A table in flash, not a switch (whose table would sit in RAM).
  static const char* const kTables[] PROGMEM = {kEn, kPt, kEs, kFr, kDe, kIt};
  const char* t = kEn;
  if (lang < sizeof kTables / sizeof kTables[0]) memcpy_P(&t, &kTables[lang], sizeof t);
  return t;
}

void calWord(uint8_t lang, uint8_t w, char* out, size_t cap) {
  if (!cap) return;
  out[0] = 0;
  if (w >= CW_COUNT) return;
  const char* p = langTable(lang);
  for (uint8_t i = 0; i < w; i++) {          // skip to the w-th word
    char c;
    while ((c = (char)pgm_read_byte(p)) && c != '|') p++;
    if (!c) return;
    p++;
  }
  char utf8[64];
  size_t n = 0;
  char c;
  while ((c = (char)pgm_read_byte(p + n)) && c != '|' && n + 1 < sizeof utf8) { utf8[n] = c; n++; }
  utf8[n] = 0;
  utf8ToFont(utf8, out, cap);
}
