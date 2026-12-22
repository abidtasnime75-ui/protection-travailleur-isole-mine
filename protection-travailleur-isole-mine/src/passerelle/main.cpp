// PASSERELLE LoRa -> PC (Heltec WiFi LoRa 32 V2)
//  - reçoit les trames du gadget (12 octets) par radio LoRa
//  - vérifie le CRC16, puis écrit UNE ligne JSON par trame sur le port série (USB)
//  - ignore les trames des balises (elles ne concernent que le gadget)
//  - reçoit des ordres du PC ("CMD,id,code,seq") et les renvoie au gadget
//  - affiche l'état et la dernière trame sur l'écran OLED
#include <Arduino.h>
#include <SPI.h>
#include <LoRa.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

// ---------- Broches radio LoRa (Heltec V2) ----------
#define LORA_SCK    5
#define LORA_MISO   19
#define LORA_MOSI   27
#define LORA_SS     18
#define LORA_RST    14
#define LORA_DIO0   26

// ---------- Écran OLED intégré ----------
#define OLED_SDA    4
#define OLED_SCL    15
#define OLED_RST    16
#define PIN_VEXT    21
#define PIN_LED     25

// ---------- Paramètres radio : IDENTIQUES aux balises et au gadget ----------
#define LORA_FREQ    868E6
#define LORA_SF      7
#define LORA_BW      125E3
#define LORA_CR      5
#define LORA_SYNC    0x12
#define LORA_TX_DBM  14

// ---------- Format des trames ----------
// Montante gadget -> passerelle (12 octets, octet de poids fort en premier)
//   0 type | 1 id | 2-3 séquence | 4 zone | 5-6 gaz | 7 température (int8)
//   8 état | 9 batterie % | 10-11 CRC16 (calculé sur les octets 0 à 9)
// Descendante passerelle -> gadget (7 octets)
//   0 type | 1 id cible | 2 code | 3-4 séquence | 5-6 CRC16 (octets 0 à 4)
#define TYPE_VIE      0x01
#define TYPE_ALERTE   0x02
#define TYPE_SOS      0x03
#define TYPE_ACK      0x04
#define TYPE_ORDRE    0x10
#define TYPE_BALISE   0x20
#define LEN_UPLINK    12
#define LEN_DOWNLINK  7

const uint32_t PERIODE_STATUT = 30000;   // ligne "gateway" toutes les 30 s
const uint32_t PERIODE_ECRAN  = 500;

Adafruit_SSD1306 ecran(128, 64, &Wire, OLED_RST);
bool ecranOk = false;

uint32_t nRx = 0, nCrcErr = 0, nLongueur = 0, nBalises = 0, nTx = 0;
uint32_t tStatut = 0, tEcran = 0, ledEteinteA = 0;

// Dernière trame valide (pour l'écran)
bool     aRecu = false;
uint8_t  dId = 0, dZone = 0, dType = 0;
uint16_t dSeq = 0;
int      dRssi = 0;
uint32_t dQuand = 0;

// CRC16-CCITT (polynôme 0x1021, valeur initiale 0xFFFF)
uint16_t crc16(const uint8_t *d, size_t n) {
  uint16_t crc = 0xFFFF;
  for (size_t i = 0; i < n; i++) {
    crc ^= (uint16_t)d[i] << 8;
    for (int b = 0; b < 8; b++) crc = (crc & 0x8000) ? (crc << 1) ^ 0x1021 : (crc << 1);
  }
  return crc;
}

void initEcran() {
  pinMode(PIN_VEXT, OUTPUT);
  digitalWrite(PIN_VEXT, LOW);
  delay(50);
  Wire.begin(OLED_SDA, OLED_SCL);
  ecranOk = ecran.begin(SSD1306_SWITCHCAPVCC, 0x3C);
  if (ecranOk) {
    ecran.clearDisplay();
    ecran.setTextColor(SSD1306_WHITE);
    ecran.setTextSize(1);
    ecran.setCursor(0, 0);
    ecran.println("PASSERELLE");
    ecran.println("Demarrage...");
    ecran.display();
  }
}

void afficher() {
  if (!ecranOk) return;
  char l[24];
  ecran.clearDisplay();
  ecran.setTextColor(SSD1306_WHITE);
  ecran.setTextSize(1);
  ecran.setCursor(0, 0);
  ecran.println("PASSERELLE LoRa");
  snprintf(l, sizeof(l), "Recues:%lu Err:%lu", (unsigned long)nRx, (unsigned long)(nCrcErr + nLongueur));
  ecran.println(l);
  snprintf(l, sizeof(l), "Balises vues: %lu", (unsigned long)nBalises);
  ecran.println(l);
  if (aRecu) {
    snprintf(l, sizeof(l), "Gadget %u seq %u", dId, dSeq);
    ecran.println(l);
    snprintf(l, sizeof(l), "Zone %u  type %u", dZone, dType);
    ecran.println(l);
    snprintf(l, sizeof(l), "RSSI %d (%lus)", dRssi, (unsigned long)((millis() - dQuand) / 1000));
    ecran.println(l);
  } else {
    ecran.println("En attente du gadget");
  }
  ecran.display();
}

bool initLoRa() {
  SPI.begin(LORA_SCK, LORA_MISO, LORA_MOSI, LORA_SS);
  LoRa.setPins(LORA_SS, LORA_RST, LORA_DIO0);
  if (!LoRa.begin(LORA_FREQ)) return false;
  LoRa.setSpreadingFactor(LORA_SF);
  LoRa.setSignalBandwidth(LORA_BW);
  LoRa.setCodingRate4(LORA_CR);
  LoRa.setSyncWord(LORA_SYNC);
  LoRa.setTxPower(LORA_TX_DBM);
  LoRa.enableCrc();
  LoRa.receive();                       // écoute en continu
  return true;
}

void traiterPaquet() {
  uint8_t buf[32];
  int n = 0;
  while (LoRa.available()) {
    int c = LoRa.read();
    if (n < (int)sizeof(buf)) buf[n++] = (uint8_t)c;
  }
  int   rssi = LoRa.packetRssi();
  float snr  = LoRa.packetSnr();
  if (n == 0) return;

  if (buf[0] == TYPE_BALISE) { nBalises++; return; }

  if (buf[0] < TYPE_VIE || buf[0] > TYPE_ACK || n != LEN_UPLINK) { nLongueur++; return; }

  uint16_t crcRecu = ((uint16_t)buf[10] << 8) | buf[11];
  if (crc16(buf, 10) != crcRecu) { nCrcErr++; return; }

  nRx++;
  aRecu = true;
  dType = buf[0]; dId = buf[1]; dSeq = ((uint16_t)buf[2] << 8) | buf[3];
  dZone = buf[4]; dRssi = rssi; dQuand = millis();
  digitalWrite(PIN_LED, HIGH);
  ledEteinteA = millis() + 80;

  // Une seule ligne JSON par trame : c'est ce que lit Node-RED
  Serial.printf("{\"event\":\"rx\",\"type\":%u,\"id\":%u,\"seq\":%u,\"zone\":%u,\"gaz\":%u,"
                "\"temp\":%d,\"etat\":%u,\"bat\":%u,\"rssi\":%d,\"snr\":%.1f}\n",
                buf[0], buf[1], dSeq, buf[4], ((uint16_t)buf[5] << 8) | buf[6],
                (int)(int8_t)buf[7], buf[8], buf[9], rssi, snr);
}

void envoyerCommande(uint8_t id, uint8_t code, uint16_t seq) {
  uint8_t f[LEN_DOWNLINK] = { TYPE_ORDRE, id, code, (uint8_t)(seq >> 8), (uint8_t)(seq & 0xFF), 0, 0 };
  uint16_t c = crc16(f, 5);
  f[5] = c >> 8;
  f[6] = c & 0xFF;

  LoRa.beginPacket();
  LoRa.write(f, LEN_DOWNLINK);
  int ok = LoRa.endPacket();            // 1 = envoyé
  LoRa.receive();                       // retour à l'écoute
  if (ok) nTx++;
  Serial.printf("{\"event\":\"tx\",\"id\":%u,\"code\":%u,\"seq\":%u,\"ok\":%s}\n",
                id, code, seq, ok ? "true" : "false");
}

void lireCommandesSerie() {
  static char ligne[48];
  static uint8_t n = 0;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      if (n) {
        ligne[n] = 0;
        n = 0;
        unsigned id, code, seq;
        if (sscanf(ligne, "CMD,%u,%u,%u", &id, &code, &seq) == 3) envoyerCommande(id, code, seq);
        else Serial.println("{\"event\":\"cmd_error\",\"msg\":\"format attendu CMD,id,code,seq\"}");
      }
    } else if (n < sizeof(ligne) - 1) {
      ligne[n++] = c;
    }
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_LED, OUTPUT);
  initEcran();

  if (!initLoRa()) {
    Serial.println("{\"event\":\"error\",\"msg\":\"radio_introuvable\"}");
    if (ecranOk) {
      ecran.clearDisplay();
      ecran.setCursor(0, 0);
      ecran.println("ERREUR RADIO LoRa");
      ecran.display();
    }
    while (true) {
      digitalWrite(PIN_LED, !digitalRead(PIN_LED));
      delay(500);
    }
  }
  Serial.println("{\"event\":\"boot\",\"msg\":\"passerelle prete\"}");
  afficher();
}

void loop() {
  if (LoRa.parsePacket() > 0) traiterPaquet();
  lireCommandesSerie();

  uint32_t t = millis();
  if (ledEteinteA && (int32_t)(t - ledEteinteA) >= 0) { digitalWrite(PIN_LED, LOW); ledEteinteA = 0; }
  if (t - tEcran >= PERIODE_ECRAN) { tEcran = t; afficher(); }
  if (t - tStatut >= PERIODE_STATUT) {
    tStatut = t;
    Serial.printf("{\"event\":\"gateway\",\"uptime_s\":%lu,\"rx\":%lu,\"crc_err\":%lu,\"bad_len\":%lu,\"beacons\":%lu,\"tx\":%lu}\n",
                  (unsigned long)(t / 1000), (unsigned long)nRx, (unsigned long)nCrcErr,
                  (unsigned long)nLongueur, (unsigned long)nBalises, (unsigned long)nTx);
  }
}
