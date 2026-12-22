/*
 * Gadget du travailleur isolé : simulation Wokwi (ESP32 générique)
 * - Capteurs : MPU6050 (chute), DHT22 (température), potentiomètre (gaz MQ simulé)
 * - Entrées  : bouton SOS, bouton ANNULER, 2 potentiomètres = RSSI des balises 1 et 2
 * - Sorties  : écran OLED, buzzer, trames affichées sur le moniteur série
 * - Radio    : SIMULÉE (voir radioSend / radioReceive). Passer SIMULATION à 0 sur la vraie carte.
 *
 * Moniteur série : lignes commençant par '#' = journal ; lignes JSON = ce que
 * la passerelle enverrait à Node-RED. Taper E, R ou C = ordre EVACUER / REVENIR / CONFIRMER.
 */
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <DHT.h>

#define SIMULATION 1   // 1 = Wokwi, 0 = vraie carte LoRa32

// ---------- Broches ----------
const int PIN_DHT = 15, PIN_GAZ = 34, PIN_RSSI1 = 35, PIN_RSSI2 = 32;
const int PIN_SOS = 4, PIN_ANN = 5, PIN_BUZ = 18;

// ---------- Paramètres (valeurs de départ, à calibrer) ----------
const uint8_t  GADGET_ID        = 1;
const uint32_t T_VIE_MS         = SIMULATION ? 10000 : 30000;  // signal de vie
const uint32_t T_BALISE_MS      = 5000;    // période d'émission d'une balise (± 1 s)
const uint32_t T_ANNULATION_MS  = 10000;   // temps laissé pour annuler une chute
const uint32_t T_IMMOBILE_MS    = 5000;    // immobilité requise pour confirmer la chute
const uint32_t T_BALISE_PERDUE  = 15000;   // balise considérée absente après ce délai
const int      GAZ_SEUIL        = 2500;    // valeur ADC (0..4095)
const float    TEMP_SEUIL       = 45.0;    // °C
const float    CHOC_G           = 2.5;     // seuil de choc en g
const float    TOL_IMMOBILE_G   = 0.15;    // écart autour de 1 g considéré comme immobile
const float    HYST_DB          = 6.0;     // écart de RSSI entre deux balises pour changer de zone
const int      N_MOY            = 4;       // taille de la moyenne glissante du RSSI

// MPU6050 : plage ±8 g. Si le choc ne se déclenche jamais dans Wokwi :
// mettre MPU_RANGE_BITS = 0x00, MPU_SCALE = 16384.0 (±2 g) et CHOC_G = 1.8
const uint8_t MPU_ADDR = 0x68;
const uint8_t MPU_RANGE_BITS = 0x10;   // 0x00 = ±2g, 0x08 = ±4g, 0x10 = ±8g
const float   MPU_SCALE = 4096.0;      // LSB par g

// ---------- États ----------
enum Etat : uint8_t { NORMAL = 0, ALERTE_GAZ = 1, CHUTE_Q = 2, HOMME_A_TERRE = 3, SOS = 4 };
const char* NOM_ETAT[]  = {"NORMAL", "ALERTE GAZ", "CHUTE ?", "HOMME A TERRE", "SOS"};
const char* NOM_ORDRE[] = {"", "EVACUER", "REVENIR ENTREE", "CONFIRMER"};

// ---------- Variables globales ----------
Adafruit_SSD1306 oled(128, 64, &Wire, -1);
DHT dht(PIN_DHT, DHT22);

Etat     etat = NORMAL;
uint16_t seqUp = 0, gaz = 0;
float    temp = 25.0, accel = 1.0;
uint8_t  zone = 0, bat = 100, codeOrdre = 0;
bool     zoneIncertaine = false, evacRecue = false;
uint32_t tChute = 0, tMouvement = 0, tVie = 0;

float    rssiBuf[2][N_MOY];
uint8_t  rssiN[2] = {0, 0}, rssiIdx[2] = {0, 0};
uint32_t rssiLast[2] = {0, 0};

struct Btn { int pin; bool last; uint32_t t; };
Btn bSOS = {PIN_SOS, true, 0}, bANN = {PIN_ANN, true, 0};

struct RxFrame { uint8_t data[16]; uint8_t len; int rssi; };

// ---------- CRC16 (CCITT-FALSE) ----------
uint16_t crc16(const uint8_t* d, size_t n) {
  uint16_t c = 0xFFFF;
  for (size_t i = 0; i < n; i++) {
    c ^= (uint16_t)d[i] << 8;
    for (int b = 0; b < 8; b++) c = (c & 0x8000) ? (c << 1) ^ 0x1021 : (c << 1);
  }
  return c;
}

// =====================================================================
//  COUCHE RADIO (le seul endroit qui change entre simulation et réel)
// =====================================================================
#if SIMULATION
uint32_t simNextBeacon[2] = {0, 0};
uint8_t  simBeaconSeq[2] = {0, 0};
uint8_t  simDownSeq = 0;

bool radioSend(const uint8_t* buf, size_t len) {
  Serial.print("# TX ");
  for (size_t i = 0; i < len; i++) Serial.printf("%02X ", buf[i]);
  Serial.println();
  return true;
}

bool radioReceive(RxFrame& f) {
  // 1) ordre venant de la surface, saisi dans le moniteur série
  while (Serial.available()) {
    char c = Serial.read();
    uint8_t code = (c == 'E' || c == 'e') ? 1 : (c == 'R' || c == 'r') ? 2 : (c == 'C' || c == 'c') ? 3 : 0;
    if (code) {
      f.data[0] = 0x10; f.data[1] = GADGET_ID; f.data[2] = code;
      f.data[3] = 0;    f.data[4] = simDownSeq++;
      uint16_t cr = crc16(f.data, 5);
      f.data[5] = cr >> 8; f.data[6] = cr & 0xFF;
      f.len = 7; f.rssi = -70;
      return true;
    }
  }
  // 2) balises : le potentiomètre donne le RSSI (au minimum = balise éteinte)
  for (int b = 0; b < 2; b++) {
    if (millis() >= simNextBeacon[b]) {
      simNextBeacon[b] = millis() + T_BALISE_MS + random(-1000, 1001);
      int adc = analogRead(b == 0 ? PIN_RSSI1 : PIN_RSSI2);
      if (adc < 50) continue;
      f.data[0] = 0x20; f.data[1] = b + 1; f.data[2] = simBeaconSeq[b]++;
      uint16_t cr = crc16(f.data, 3);
      f.data[3] = cr >> 8; f.data[4] = cr & 0xFF;
      f.len = 5;
      f.rssi = map(adc, 50, 4095, -100, -40) + random(-2, 3);  // bruit simulé
      return true;
    }
  }
  return false;
}
#else
bool radioSend(const uint8_t* buf, size_t len) {
  // Vraie carte, exemple avec la bibliothèque LoRa (broches propres à ta carte) :
  //   LoRa.beginPacket(); LoRa.write(buf, len); return LoRa.endPacket();
  return false;
}
bool radioReceive(RxFrame& f) {
  // int n = LoRa.parsePacket();
  // if (n > 0 && n <= 16) { for (int i = 0; i < n; i++) f.data[i] = LoRa.read();
  //   f.len = n; f.rssi = LoRa.packetRssi(); return true; }
  return false;
}
#endif

// =====================================================================
//  TRAMES
// =====================================================================
// Trame montante de 12 octets : type, id, seq(2), zone, gaz(2), temp, etat, batterie, crc(2)
void sendUplink(uint8_t type, uint8_t etatField) {
  uint8_t f[12];
  f[0] = type; f[1] = GADGET_ID; f[2] = seqUp >> 8; f[3] = seqUp & 0xFF;
  f[4] = zone; f[5] = gaz >> 8; f[6] = gaz & 0xFF;
  f[7] = (int8_t)lroundf(temp);
  f[8] = etatField; f[9] = bat;
  uint16_t cr = crc16(f, 10);
  f[10] = cr >> 8; f[11] = cr & 0xFF;
  radioSend(f, 12);
#if SIMULATION
  // Ce que la passerelle enverrait sur le port USB vers Node-RED
  char js[160];
  snprintf(js, sizeof(js),
    "{\"id\":%u,\"type\":%u,\"seq\":%u,\"zone\":%u,\"gaz\":%u,\"temp\":%d,\"etat\":%u,\"bat\":%u,\"rssi\":-80}",
    GADGET_ID, type, seqUp, zone, gaz, (int)(int8_t)f[7], etatField, bat);
  Serial.println(js);
#endif
  seqUp++;
  tVie = millis();
}

void setState(Etat n) {
  if (n == etat) return;
  etat = n;
  Serial.printf("# etat -> %s\n", NOM_ETAT[etat]);
  sendUplink(n == SOS ? 0x03 : (n == NORMAL ? 0x01 : 0x02), etat);
}

// =====================================================================
//  LOCALISATION PAR ZONES (RSSI des balises)
// =====================================================================
void pushRssi(int b, int rssi) {
  rssiBuf[b][rssiIdx[b]] = rssi;
  rssiIdx[b] = (rssiIdx[b] + 1) % N_MOY;
  if (rssiN[b] < N_MOY) rssiN[b]++;
  rssiLast[b] = millis();
}
float avgRssi(int b) {
  float s = 0; for (int i = 0; i < rssiN[b]; i++) s += rssiBuf[b][i];
  return s / rssiN[b];
}
bool heard(int b) { return rssiN[b] > 0 && (millis() - rssiLast[b]) < T_BALISE_PERDUE; }

void updateZone() {
  bool h1 = heard(0), h2 = heard(1);
  uint8_t old = zone;
  zoneIncertaine = false;
  if (!h1 && !h2) {
    zone = 0;                                  // hors portée
  } else if (h1 && h2) {
    float d = avgRssi(0) - avgRssi(1);         // > 0 : plus proche de la balise 1
    if (d > HYST_DB) zone = 1;
    else if (d < -HYST_DB) zone = 3;
    else zone = 2;
  } else {
    zoneIncertaine = true;                     // une balise manque : on garde la dernière zone
    if (zone == 0) zone = h1 ? 1 : 3;
  }
  if (zone != old) Serial.printf("# zone %u -> %u\n", old, zone);
}

// =====================================================================
//  RÉCEPTION
// =====================================================================
void handleFrame(const RxFrame& f) {
  if (f.len < 4) return;
  uint16_t c  = crc16(f.data, f.len - 2);
  uint16_t rx = ((uint16_t)f.data[f.len - 2] << 8) | f.data[f.len - 1];
  if (c != rx) { Serial.println("# CRC invalide, trame ignoree"); return; }

  if (f.data[0] == 0x20 && f.len == 5) {                    // balise
    int b = f.data[1] - 1;
    if (b < 0 || b > 1) return;
    pushRssi(b, f.rssi);
    Serial.printf("# balise %d : RSSI %d dBm (moyenne %.1f)\n", b + 1, f.rssi, avgRssi(b));
    updateZone();
  } else if (f.data[0] == 0x10 && f.len == 7 && f.data[1] == GADGET_ID) {   // ordre
    evacRecue = true;
    codeOrdre = (f.data[2] <= 3) ? f.data[2] : 0;
    Serial.printf("# ordre recu : %s\n", NOM_ORDRE[codeOrdre]);
    sendUplink(0x04, 5);                                    // acquittement
  }
}

// =====================================================================
//  CAPTEURS
// =====================================================================
bool readAccel() {
  Wire.beginTransmission(MPU_ADDR); Wire.write(0x3B);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((int)MPU_ADDR, 6, (int)true) < 6) return false;
  int16_t ax = (Wire.read() << 8) | Wire.read();
  int16_t ay = (Wire.read() << 8) | Wire.read();
  int16_t az = (Wire.read() << 8) | Wire.read();
  accel = sqrtf((float)ax * ax + (float)ay * ay + (float)az * az) / MPU_SCALE;
  return true;
}

bool pressed(Btn& b) {
  bool v = digitalRead(b.pin);
  if (v != b.last && millis() - b.t > 30) {
    b.t = millis(); b.last = v;
    if (v == LOW) return true;
  }
  return false;
}

// =====================================================================
//  MACHINE À ÉTATS
// =====================================================================
void updateState() {
  uint32_t now = millis();
  if (pressed(bSOS)) setState(SOS);
  if (pressed(bANN)) {
    if (evacRecue) evacRecue = false;                       // 1er appui : ferme l'ordre
    else if (etat == CHUTE_Q || etat == SOS || etat == HOMME_A_TERRE) setState(NORMAL);
  }
  switch (etat) {
    case NORMAL:
    case ALERTE_GAZ:
      if (accel > CHOC_G) { tChute = tMouvement = now; setState(CHUTE_Q); }
      else if (etat == NORMAL && (gaz > GAZ_SEUIL || temp > TEMP_SEUIL)) setState(ALERTE_GAZ);
      else if (etat == ALERTE_GAZ && gaz < GAZ_SEUIL - 200 && temp < TEMP_SEUIL - 2) setState(NORMAL);
      break;
    case CHUTE_Q:
      if (fabsf(accel - 1.0f) > TOL_IMMOBILE_G) tMouvement = now;
      if (now - tChute >= T_ANNULATION_MS)
        setState((now - tMouvement >= T_IMMOBILE_MS) ? HOMME_A_TERRE : NORMAL);
      break;
    default: break;                                         // SOS et HOMME A TERRE : fin par ANNULER
  }
}

// =====================================================================
//  BUZZER ET ÉCRAN
// =====================================================================
void updateBuzzer() {
  static int lastFreq = -1;
  uint32_t t = millis();
  int freq = 0;
  if (evacRecue) freq = ((t / 150) % 2) ? 2500 : 1500;
  else switch (etat) {
    case ALERTE_GAZ:     freq = ((t % 1000) < 200) ? 2000 : 0; break;
    case CHUTE_Q:        freq = ((t % 400) < 150) ? 2400 : 0; break;
    case HOMME_A_TERRE:
    case SOS:            freq = ((t / 250) % 2) ? 2800 : 1800; break;
    default: break;
  }
  if (freq != lastFreq) { if (freq) tone(PIN_BUZ, freq); else noTone(PIN_BUZ); lastFreq = freq; }
}

void drawScreen() {
  char l[28];
  oled.clearDisplay(); oled.setTextSize(1); oled.setTextColor(SSD1306_WHITE);
  oled.setCursor(0, 0);  oled.print(NOM_ETAT[etat]);
  if (zone == 0) snprintf(l, sizeof(l), "Zone: hors portee");
  else snprintf(l, sizeof(l), "Zone: %u%s", zone, zoneIncertaine ? " ?" : "");
  oled.setCursor(0, 11); oled.print(l);
  snprintf(l, sizeof(l), "Gaz:%u T:%.1fC", gaz, temp);
  oled.setCursor(0, 22); oled.print(l);
  snprintf(l, sizeof(l), "Acc:%.2fg Bat:%u%%", accel, bat);
  oled.setCursor(0, 33); oled.print(l);
  if (evacRecue) {
    oled.setCursor(0, 46); oled.print("!! "); oled.print(NOM_ORDRE[codeOrdre]); oled.print(" !!");
    oled.setCursor(0, 56); oled.print("ANNULER = fermer");
  }
  oled.display();
}

// =====================================================================
void setup() {
  Serial.begin(115200);
  pinMode(PIN_SOS, INPUT_PULLUP); pinMode(PIN_ANN, INPUT_PULLUP);
  pinMode(PIN_BUZ, OUTPUT);
  Wire.begin(21, 22);
  Wire.beginTransmission(MPU_ADDR); Wire.write(0x6B); Wire.write(0); Wire.endTransmission();           // réveil
  Wire.beginTransmission(MPU_ADDR); Wire.write(0x1C); Wire.write(MPU_RANGE_BITS); Wire.endTransmission(); // plage
  dht.begin();
  if (!oled.begin(SSD1306_SWITCHCAPVCC, 0x3C)) Serial.println("# OLED introuvable");
  randomSeed(micros());
#if SIMULATION
  for (int b = 0; b < 2; b++) simNextBeacon[b] = millis() + random(500, 3000);
#endif
  Serial.println("# Gadget demarre. Taper E / R / C pour envoyer un ordre.");
  sendUplink(0x01, NORMAL);
}

void loop() {
  static uint32_t tSens = 0, tDht = 0, tDraw = 0, tZone = 0;
  uint32_t now = millis();

  RxFrame f;
  if (radioReceive(f)) handleFrame(f);

  if (now - tSens >= 100)  { tSens = now; readAccel(); gaz = analogRead(PIN_GAZ); }
  if (now - tDht >= 2000)  { tDht = now; float t = dht.readTemperature(); if (!isnan(t)) temp = t; }
  if (now - tZone >= 1000) { tZone = now; updateZone(); }

  updateState();

  if (now - tVie >= T_VIE_MS) sendUplink(0x01, etat);       // signal de vie

  updateBuzzer();
  if (now - tDraw >= 250) { tDraw = now; drawScreen(); }
}
