#include <Arduino.h>
#include <SPI.h>
#include <LoRa.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

#ifndef BALISE_ID
#error "BALISE_ID non defini dans platformio.ini"
#endif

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

// ---------- Paramètres radio ----------
// Ils doivent être IDENTIQUES sur les balises, le gadget et la passerelle
#define LORA_FREQ    868E6
#define LORA_SF      7
#define LORA_BW      125E3
#define LORA_CR      5
#define LORA_SYNC    0x12
#define LORA_TX_DBM  14

// ---------- Trame balise ----------
#define TYPE_BALISE  0x20
const uint32_t PERIODE_BASE = 5000;   // une émission toutes les 5 s...
const uint32_t ALEA         = 1000;   // ...avec un décalage aléatoire de ± 1 s

Adafruit_SSD1306 ecran(128, 64, &Wire, OLED_RST);

uint8_t  sequence = 0;
uint32_t nbEnvois = 0;
uint32_t prochainEnvoi = 0;

// CRC16-CCITT (polynôme 0x1021, valeur initiale 0xFFFF)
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

void afficher(const char *etat) {
  char ligne[22];
  ecran.clearDisplay();
  ecran.setTextColor(SSD1306_WHITE);

  ecran.setTextSize(2);
  ecran.setCursor(0, 0);
  snprintf(ligne, sizeof(ligne), "BALISE %d", BALISE_ID);
  ecran.println(ligne);

  ecran.setTextSize(1);
  ecran.setCursor(0, 24);
  snprintf(ligne, sizeof(ligne), "Trames envoyees: %lu", (unsigned long)nbEnvois);
  ecran.println(ligne);
  snprintf(ligne, sizeof(ligne), "Sequence: %u", sequence);
  ecran.println(ligne);
  ecran.println(etat);
  ecran.display();
}

void initEcran() {
  pinMode(PIN_VEXT, OUTPUT);
  digitalWrite(PIN_VEXT, LOW);
  delay(50);
  Wire.begin(OLED_SDA, OLED_SCL);
  ecran.begin(SSD1306_SWITCHCAPVCC, 0x3C);
  afficher("Demarrage...");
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
  return true;
}

void envoyerBalise() {
  // Trame de 5 octets : [type][id][sequence][CRC haut][CRC bas]
  uint8_t trame[5];
  trame[0] = TYPE_BALISE;
  trame[1] = BALISE_ID;
  trame[2] = sequence;
  uint16_t crc = crc16(trame, 3);
  trame[3] = crc >> 8;
  trame[4] = crc & 0xFF;

  digitalWrite(PIN_LED, HIGH);
  LoRa.beginPacket();
  LoRa.write(trame, sizeof(trame));
  LoRa.endPacket();
  digitalWrite(PIN_LED, LOW);

  Serial.printf("Balise %d -> seq=%u  trame: %02X %02X %02X %02X %02X\n",
                BALISE_ID, sequence, trame[0], trame[1], trame[2], trame[3], trame[4]);
  sequence++;
  nbEnvois++;
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_LED, OUTPUT);
  initEcran();

  if (!initLoRa()) {
    Serial.println("ERREUR : radio LoRa introuvable");
    afficher("ERREUR RADIO LoRa");
    while (true) delay(1000);
  }

  Serial.printf("Balise %d prete\n", BALISE_ID);
  afficher("En emission");
  prochainEnvoi = millis() + random(0, PERIODE_BASE);   // départ décalé
}

void loop() {
  if ((int32_t)(millis() - prochainEnvoi) >= 0) {
    envoyerBalise();
    afficher("En emission");
    prochainEnvoi = millis() + PERIODE_BASE - ALEA + random(0, 2 * ALEA + 1);
  }
}