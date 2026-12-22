// Gadget du travailleur isolé (Heltec WiFi LoRa 32 V2)
// Version assemblée : lecture des capteurs + écoute des balises + émission vers la passerelle.
// Si ta version finale diffère, remplace ce fichier par la tienne.
#include <Arduino.h>
#include <Wire.h>
#include <SPI.h>
#include <LoRa.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <DHT.h>

// ---------- Broches des capteurs ----------
#define PIN_MPU_SDA   23
#define PIN_MPU_SCL   22
#define PIN_DHT       17
#define PIN_MQ4       36
#define PIN_SOS       2
#define PIN_LED       25

// ---------- Écran OLED intégré (Heltec V2) ----------
#define OLED_SDA      4
#define OLED_SCL      15
#define OLED_RST      16
#define PIN_VEXT      21     // LOW = alimentation de l'écran activée

// ---------- Radio LoRa (Heltec V2) ----------
#define LORA_SCK      5
#define LORA_MISO     19
#define LORA_MOSI     27
#define LORA_SS       18
#define LORA_RST      14
#define LORA_DIO0     26

// Paramètres IDENTIQUES à ceux des balises et de la passerelle
#define LORA_FREQ     868E6
#define LORA_SF       7
#define LORA_BW       125E3
#define LORA_CR       5
#define LORA_SYNC     0x12

#define TYPE_BALISE   0x20
const uint32_t DELAI_BALISE_PERDUE = 20000;   // balise "absente" après 20 s

#define DHT_TYPE          DHT11
#define FACTEUR_DIVISEUR  2.0f   // diviseur 10 kΩ / 10 kΩ

// ---------- MPU6050 / MPU6500 (lecture directe) ----------
#define MPU_ADRESSE   0x68
const float LSB_PAR_G = 4096.0f;   // sensibilité en plage ±8 g

// ---------- Périodes (ms) ----------
const uint32_t PERIODE_MPU   = 50;
const uint32_t PERIODE_DHT   = 2000;
const uint32_t PERIODE_MQ4   = 500;
const uint32_t PERIODE_ECRAN = 500;
const uint32_t PERIODE_SERIE = 1000;

Adafruit_SSD1306 ecran(128, 64, &Wire, OLED_RST);
DHT dht(PIN_DHT, DHT_TYPE);

// ---------- Suivi d'une balise ----------
struct SuiviBalise {
  int      historique[4] = {0, 0, 0, 0};
  uint8_t  nb = 0;            // nombre de mesures valides (0..4)
  uint8_t  idx = 0;
  int      dernierRssi = 0;
  uint32_t dernierVu = 0;     // millis() de la dernière réception
  bool     vue = false;

  void ajouter(int rssi) {
    historique[idx] = rssi;
    idx = (idx + 1) % 4;
    if (nb < 4) nb++;
    dernierRssi = rssi;
    dernierVu = millis();
    vue = true;
  }
  bool presente() const { return vue && (millis() - dernierVu < DELAI_BALISE_PERDUE); }
  float moyenne() const {
    if (nb == 0) return 0;
    float s = 0;
    for (uint8_t i = 0; i < nb; i++) s += historique[i];
    return s / nb;
  }
};
SuiviBalise balise[3];   // cases 1 et 2 utilisées

// ---------- Toutes les mesures ----------
struct Mesures {
  float ax = 0, ay = 0, az = 0;
  float accG = 0;
  float temperature = NAN;
  float humidite = NAN;
  int   mq4Brut = 0;
  float mq4Volts = 0;
  bool  sos = false;
  bool  mpuOk = false;
  bool  dhtOk = false;
  bool  radioOk = false;
} m;

// ---------- Réception radio (appelée par interruption) ----------
volatile bool    trameRecue = false;
volatile uint8_t tampon[8];
volatile uint8_t tailleTampon = 0;
volatile int     rssiTampon = 0;

void surReception(int taille) {
  if (taille <= 0 || taille > 8) return;
  for (int i = 0; i < taille; i++) tampon[i] = LoRa.read();
  tailleTampon = taille;
  rssiTampon = LoRa.packetRssi();
  trameRecue = true;
}

uint16_t crc16(const uint8_t *donnees, size_t n) {
  uint16_t crc = 0xFFFF;
  for (size_t i = 0; i < n; i++) {
    crc ^= (uint16_t)donnees[i] << 8;
    for (int b = 0; b < 8; b++) {
      crc = (crc & 0x8000) ? (crc << 1) ^ 0x1021 : (crc << 1);
    }
  }
  return crc;
}

void traiterTrame() {
  if (!trameRecue) return;

  uint8_t t[8];
  uint8_t n;
  int rssi;
  noInterrupts();
  n = tailleTampon;
  rssi = rssiTampon;
  for (uint8_t i = 0; i < n; i++) t[i] = tampon[i];
  trameRecue = false;
  interrupts();

  // Trame balise : [type][id][sequence][CRC haut][CRC bas]
  if (n != 5 || t[0] != TYPE_BALISE) return;     // autre type de trame : ignorée
  uint16_t crcRecu = ((uint16_t)t[3] << 8) | t[4];
  if (crc16(t, 3) != crcRecu) {
    Serial.println("Trame balise : CRC invalide");
    return;
  }
  uint8_t id = t[1];
  if (id < 1 || id > 2) return;

  balise[id].ajouter(rssi);
  Serial.printf("Balise %u recue : seq=%u RSSI=%d dBm (moy=%.1f)\n",
                id, t[2], rssi, balise[id].moyenne());
}

bool echeance(uint32_t &dernier, uint32_t periode) {
  uint32_t maintenant = millis();
  if (maintenant - dernier >= periode) {
    dernier = maintenant;
    return true;
  }
  return false;
}

// ---------- MPU : registres ----------
void ecrireRegistreMPU(uint8_t reg, uint8_t valeur) {
  Wire1.beginTransmission(MPU_ADRESSE);
  Wire1.write(reg);
  Wire1.write(valeur);
  Wire1.endTransmission();
}

uint8_t lireRegistreMPU(uint8_t reg) {
  Wire1.beginTransmission(MPU_ADRESSE);
  Wire1.write(reg);
  Wire1.endTransmission(false);
  Wire1.requestFrom((uint8_t)MPU_ADRESSE, (uint8_t)1);
  return Wire1.available() ? Wire1.read() : 0xFF;
}

// ---------- Initialisations ----------
void initEcran() {
  pinMode(PIN_VEXT, OUTPUT);
  digitalWrite(PIN_VEXT, LOW);
  delay(50);
  Wire.begin(OLED_SDA, OLED_SCL);
  if (!ecran.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    Serial.println("OLED introuvable");
    return;
  }
  ecran.clearDisplay();
  ecran.setTextColor(SSD1306_WHITE);
  ecran.setTextSize(1);
  ecran.setCursor(0, 0);
  ecran.println("Demarrage...");
  ecran.display();
}

void initMPU() {
  Wire1.begin(PIN_MPU_SDA, PIN_MPU_SCL);
  Wire1.setClock(400000);

  uint8_t id = lireRegistreMPU(0x75);
  Serial.printf("MPU WHO_AM_I = 0x%02X\n", id);
  m.mpuOk = (id == 0x68 || id == 0x70 || id == 0x71 || id == 0x73);
  if (!m.mpuOk) {
    Serial.println("MPU introuvable");
    return;
  }
  ecrireRegistreMPU(0x6B, 0x80);
  delay(100);
  ecrireRegistreMPU(0x6B, 0x01);
  ecrireRegistreMPU(0x1C, 0x10);
  ecrireRegistreMPU(0x1A, 0x04);
  ecrireRegistreMPU(0x1D, 0x04);
  delay(50);
}

void initRadio() {
  SPI.begin(LORA_SCK, LORA_MISO, LORA_MOSI, LORA_SS);
  LoRa.setPins(LORA_SS, LORA_RST, LORA_DIO0);
  if (!LoRa.begin(LORA_FREQ)) {
    Serial.println("ERREUR : radio LoRa introuvable");
    return;
  }
  LoRa.setSpreadingFactor(LORA_SF);
  LoRa.setSignalBandwidth(LORA_BW);
  LoRa.setCodingRate4(LORA_CR);
  LoRa.setSyncWord(LORA_SYNC);
  LoRa.enableCrc();
  LoRa.onReceive(surReception);
  LoRa.receive();            // écoute en continu
  m.radioOk = true;
  Serial.println("Radio LoRa prete (ecoute des balises)");
}

// ---------- Lectures ----------
void lireMPU() {
  if (!m.mpuOk) return;
  Wire1.beginTransmission(MPU_ADRESSE);
  Wire1.write(0x3B);
  if (Wire1.endTransmission(false) != 0) return;
  if (Wire1.requestFrom((uint8_t)MPU_ADRESSE, (uint8_t)6) != 6) return;

  int16_t rx = (Wire1.read() << 8) | Wire1.read();
  int16_t ry = (Wire1.read() << 8) | Wire1.read();
  int16_t rz = (Wire1.read() << 8) | Wire1.read();

  m.ax = rx / LSB_PAR_G;
  m.ay = ry / LSB_PAR_G;
  m.az = rz / LSB_PAR_G;
  m.accG = sqrtf(m.ax * m.ax + m.ay * m.ay + m.az * m.az);
}

void lireDHT() {
  float t = dht.readTemperature();
  float h = dht.readHumidity();
  if (isnan(t) || isnan(h)) {
    m.dhtOk = false;
    return;
  }
  m.dhtOk = true;
  m.temperature = t;
  m.humidite = h;
}

void lireMQ4() {
  m.mq4Brut  = analogRead(PIN_MQ4);
  m.mq4Volts = analogReadMilliVolts(PIN_MQ4) / 1000.0f * FACTEUR_DIVISEUR;
}

bool lireBouton() {
  bool avant = m.sos;
  m.sos = (digitalRead(PIN_SOS) == LOW);
  digitalWrite(PIN_LED, m.sos);
  return m.sos != avant;
}

// ---------- Affichage ----------
void ligneBalise(char *ligne, size_t taille, uint8_t id) {
  if (balise[id].presente()) {
    snprintf(ligne, taille, "B%u: %.0f dBm (%lus)", id, balise[id].moyenne(),
             (unsigned long)((millis() - balise[id].dernierVu) / 1000));
  } else {
    snprintf(ligne, taille, "B%u: ---", id);
  }
}

void afficherMesures() {
  char ligne[28];
  ecran.clearDisplay();
  ecran.setTextColor(SSD1306_WHITE);
  ecran.setTextSize(1);
  ecran.setCursor(0, 0);
  ecran.println("TRAVAILLEUR ISOLE");

  if (m.dhtOk) snprintf(ligne, sizeof(ligne), "T:%.1fC  H:%.0f%%", m.temperature, m.humidite);
  else         snprintf(ligne, sizeof(ligne), "T:--  H:--  (DHT?)");
  ecran.println(ligne);

  if (m.mpuOk) snprintf(ligne, sizeof(ligne), "Acc: %.2f g", m.accG);
  else         snprintf(ligne, sizeof(ligne), "Acc: -- (MPU?)");
  ecran.println(ligne);

  snprintf(ligne, sizeof(ligne), "Gaz: %.2fV (%d)", m.mq4Volts, m.mq4Brut);
  ecran.println(ligne);

  if (m.radioOk) {
    ligneBalise(ligne, sizeof(ligne), 1);
    ecran.println(ligne);
    ligneBalise(ligne, sizeof(ligne), 2);
    ecran.println(ligne);
  } else {
    ecran.println("RADIO LoRa : ERREUR");
  }

  ecran.println("SOS: --");
  ecran.display();
}

void afficherSOS() {
  ecran.clearDisplay();
  ecran.fillRect(0, 0, 128, 64, SSD1306_WHITE);
  ecran.setTextColor(SSD1306_BLACK);
  ecran.setTextSize(3);
  ecran.setCursor(37, 10);
  ecran.print("SOS");
  ecran.setTextSize(1);
  ecran.setCursor(25, 46);
  ecran.print("Bouton appuye");
  ecran.display();
  ecran.setTextColor(SSD1306_WHITE);
}

void afficherEcran() {
  if (m.sos) afficherSOS();
  else       afficherMesures();
}

void afficherSerie() {
  Serial.printf("T=%.1f H=%.0f | acc=%.2fg | MQ4 brut=%d %.2fV | SOS=%d | B1=%s B2=%s\n",
                m.temperature, m.humidite, m.accG, m.mq4Brut, m.mq4Volts, m.sos,
                balise[1].presente() ? "ok" : "---",
                balise[2].presente() ? "ok" : "---");
}

// ---------- Émission vers la passerelle ----------
// Trame montante de 12 octets :
// [type][id][seq haut][seq bas][zone][gaz haut][gaz bas][temp][etat][batterie][CRC haut][CRC bas]
#define TYPE_VIE   0x01
#define TYPE_SOS   0x03
#define ID_GADGET  1

const uint32_t PERIODE_VIE = 30000;   // signal de vie toutes les 30 s
const uint32_t DELAI_SOS   = 2000;    // délai minimal entre deux SOS (rebond du bouton)
uint16_t seqEmission = 0;
uint32_t tVie = 0;
uint32_t tDernierSOS = 0;

// Zone déduite des deux balises (0 = hors portée)
uint8_t calculerZone() {
  bool b1 = balise[1].presente();
  bool b2 = balise[2].presente();
  if (!b1 && !b2) return 0;
  if (b1 && !b2)  return 1;
  if (!b1 && b2)  return 3;
  float diff = balise[1].moyenne() - balise[2].moyenne();   // RSSI(B1) - RSSI(B2)
  if (diff > 6)  return 1;
  if (diff < -6) return 3;
  return 2;
}

void envoyerTrame(uint8_t type, uint8_t etat) {
  uint8_t f[12];
  uint16_t gazMv = (uint16_t)(m.mq4Volts * 1000.0f);   // sortie du MQ-4 en millivolts (non étalonnée en ppm)
  f[0] = type;
  f[1] = ID_GADGET;
  f[2] = seqEmission >> 8;
  f[3] = seqEmission & 0xFF;
  f[4] = calculerZone();
  f[5] = gazMv >> 8;
  f[6] = gazMv & 0xFF;
  f[7] = m.dhtOk ? (uint8_t)(int8_t)roundf(m.temperature) : 127;   // 127 = invalide
  f[8] = etat;                                                      // 0 normal, 4 SOS
  f[9] = 255;                                                       // batterie : non mesurée
  uint16_t c = crc16(f, 10);
  f[10] = c >> 8;
  f[11] = c & 0xFF;

  LoRa.beginPacket();
  LoRa.write(f, sizeof(f));
  LoRa.endPacket();
  LoRa.receive();            // retourner à l'écoute des balises

  Serial.printf("Trame envoyee type=%u seq=%u zone=%u\n", type, seqEmission, f[4]);
  seqEmission++;
}

void gererEmission() {
  if (!m.radioOk) return;

  static bool sosAvant = false;
  if (m.sos && !sosAvant && millis() - tDernierSOS > DELAI_SOS) {
    tDernierSOS = millis();
    envoyerTrame(TYPE_SOS, 4);               // SOS : envoi immédiat à l'appui
  }
  sosAvant = m.sos;

  if (millis() - tVie >= PERIODE_VIE) {      // signal de vie
    tVie = millis();
    envoyerTrame(TYPE_VIE, m.sos ? 4 : 0);
  }
}

// ---------- Programme principal ----------
void setup() {
  Serial.begin(115200);
  pinMode(PIN_SOS, INPUT_PULLUP);
  pinMode(PIN_LED, OUTPUT);

  analogReadResolution(12);
  analogSetPinAttenuation(PIN_MQ4, ADC_11db);

  initEcran();
  initMPU();
  dht.begin();
  initRadio();
  Serial.println("Gadget pret");
}

void loop() {
  static uint32_t tMPU = 0, tDHT = 0, tMQ4 = 0, tEcran = 0, tSerie = 0;

  traiterTrame();
  gererEmission();

  if (lireBouton()) {
    afficherEcran();
    tEcran = millis();
  }

  if (echeance(tMPU,   PERIODE_MPU))   lireMPU();
  if (echeance(tDHT,   PERIODE_DHT))   lireDHT();
  if (echeance(tMQ4,   PERIODE_MQ4))   lireMQ4();
  if (echeance(tEcran, PERIODE_ECRAN)) afficherEcran();
  if (echeance(tSerie, PERIODE_SERIE)) afficherSerie();
}