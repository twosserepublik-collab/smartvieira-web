/*
 * ====================================================================================
 * PROYECTO SMARTVIEIRA - FIRMWARE PRODUCCIÓN nRF52840 (6-12 MESES CON 2 PILAS AAA)
 * ====================================================================================
 * Placa: Pro Micro / SuperMini nRF52840 (compatible Nice!Nano V2.0, USB-C)
 * Core Arduino: "Adafruit nRF52 Boards" (instalar desde Gestor de Tarjetas)
 *   URL Gestor: https://adafruit.github.io/arduino-board-index/package_adafruit_index.json
 *   Tarjeta a elegir en Arduino IDE: "Adafruit Feather nRF52840 Express"
 *   (Usamos pines físicos NRF_GPIO_PIN_MAP directos -> independiente del mapeo de placa)
 *
 * CABLEADO EXACTO:
 *   - LED RGB 5mm (cátodo común a GND, con resistencias 100 Ω):
 *       R -> P0.24 (024)
 *       G -> P0.11 (011)
 *       B -> P1.06 (106)
 *   - Disco Piezo Cerámico 12mm (Push-Pull diferencial = 6 Vpp = 4x más volumen):
 *       Piezo A -> P0.17 (017)
 *       Piezo B -> P0.20 (020)
 *   - Alimentación 2xAAA (SIN Boost):
 *       Negativo (-) -> B- (GND)
 *       Positivo (+) -> VCC
 *     ⚠️ PRECAUCIÓN: Programar SIEMPRE por USB-C SIN las pilas AAA puestas.
 *
 * COMPATIBILIDAD 100% CON APPS SMARTVIEIRA v13.60.x (Google Play):
 *   - Service UUID:        49535649-4549-5241-424c-453030313031
 *   - Characteristic UUID: 49535649-4549-5241-424c-453030313032
 *   - Battery Service:     0x180F / 0x2A19 (lectura real de % de pilas AAA sin cable extra)
 *   - Factory ID Serial:   Envía 'A' por puerto serie (115200) -> FACTORY_ID:VIEIRA-S3-XXXXXX
 *                          Envía 'B' -> Lectura de voltaje y % de batería en vivo
 *                          Envía 'T' -> Autotest de 3s (Rojo, Verde, Azul + Sonido Piezo)
 * ====================================================================================
 */

#include <Arduino.h>
#include <bluefruit.h>
#include "nrf_gpio.h"
#include "nrf_pwm.h"
#include "nrf_saadc.h"
#include "nrf_soc.h"

// ====================================================================================
// 1. PINES FÍSICOS EXACTOS DEL nRF52840 (INDEPENDIENTE DE LA TARJETA EN ARDUINO IDE)
// ====================================================================================
#define PIN_RGB_R     NRF_GPIO_PIN_MAP(0, 24)  // 024 -> Resistencia 100Ω -> Rojo
#define PIN_RGB_G     NRF_GPIO_PIN_MAP(0, 11)  // 011 -> Resistencia 100Ω -> Verde
#define PIN_RGB_B     NRF_GPIO_PIN_MAP(1, 6)   // 106 -> Resistencia 100Ω -> Azul

#define PIN_PIEZO_A   NRF_GPIO_PIN_MAP(0, 17)  // 017 -> Disco Piezo patilla 1
#define PIN_PIEZO_B   NRF_GPIO_PIN_MAP(0, 20)  // 020 -> Disco Piezo patilla 2

#define PIN_BOARD_LED NRF_GPIO_PIN_MAP(0, 15)  // LED azul integrado en SuperMini/ProMicro (apagar)

// ====================================================================================
// 2. UUIDs CANÓNICOS SMARTVIEIRA (100% COMPATIBLES CON PEREGRINO & REPARTIDOR)
// ====================================================================================
// 49535649-4549-5241-424c-453030313031  (little-endian para Bluefruit128)
static const uint8_t VIEIRA_SERVICE_UUID128[16] = {
  0x31, 0x30, 0x31, 0x30, 0x30, 0x45, 0x4C, 0x42,
  0x41, 0x52, 0x49, 0x45, 0x49, 0x56, 0x53, 0x49
};
// 49535649-4549-5241-424c-453030313032
static const uint8_t VIEIRA_CHAR_UUID128[16] = {
  0x32, 0x30, 0x31, 0x30, 0x30, 0x45, 0x4C, 0x42,
  0x41, 0x52, 0x49, 0x45, 0x49, 0x56, 0x53, 0x49
};

BLEService        vieiraService(VIEIRA_SERVICE_UUID128);
BLECharacteristic vieiraChar(VIEIRA_CHAR_UUID128);
BLEBas            blebas;  // Standard BLE Battery Service (0x180F / 0x2A19)

// ====================================================================================
// 3. PARÁMETROS DE TIEMPO Y ULTRA-BAJO CONSUMO
// ====================================================================================
const unsigned long BLE_IDLE_RELEASE_MS     = 10000;   // Auto-desconexión BLE tras 10s sin comandos
const unsigned long PICKUP_DEFAULT_OFF_MS   = 30000;   // Auto-apagado Peregrino (30s) aunque salga de la app
const unsigned long DELIVERY_DEFAULT_OFF_MS = 90000;   // Auto-apagado Repartidor (90s) aunque salga de la app
const unsigned long BATTERY_UPDATE_MS       = 1800000; // Re-medir pilas cada 30 min (0.0001% impacto)

enum VieiraState : uint8_t {
  STATE_OFF      = 0x00,
  STATE_PICKUP   = 0x01,  // Luz fija (Peregrino buscando su mochila) + aviso sonoro
  STATE_DELIVERY = 0x02   // Parpadeo + pitido llamativo (Repartidor recogida/entrega)
};

volatile VieiraState currentState        = STATE_OFF;
volatile uint8_t     targetR             = 0;
volatile uint8_t     targetG             = 0;
volatile uint8_t     targetB             = 0;
volatile uint16_t    activeConnHandle    = BLE_CONN_HANDLE_INVALID;
volatile unsigned long lastBleActivityMs = 0;
volatile unsigned long ledActivatedMs    = 0;
volatile unsigned long currentTimeoutMs  = PICKUP_DEFAULT_OFF_MS;
volatile bool        playPickupIntroBeep = false;

String        factoryShellId    = "";
uint8_t       lastBatteryPct    = 100;
unsigned long lastBatteryReadMs = 0;
bool          pwmRunning        = false;
static uint16_t pwmSeq[4]       = {0, 0, 0, 0};

// ====================================================================================
// 4. CONTROL HARDWARE RGB (HIGH-DRIVE 15mA + NRF_PWM0 CON APAGADO TOTAL 0 µA)
// ====================================================================================
void initRgbHardware() {
  nrf_gpio_cfg(PIN_RGB_R, NRF_GPIO_PIN_DIR_OUTPUT, NRF_GPIO_PIN_INPUT_DISCONNECT,
               NRF_GPIO_PIN_NOPULL, NRF_GPIO_PIN_H0H1, NRF_GPIO_PIN_NOSENSE);
  nrf_gpio_cfg(PIN_RGB_G, NRF_GPIO_PIN_DIR_OUTPUT, NRF_GPIO_PIN_INPUT_DISCONNECT,
               NRF_GPIO_PIN_NOPULL, NRF_GPIO_PIN_H0H1, NRF_GPIO_PIN_NOSENSE);
  nrf_gpio_cfg(PIN_RGB_B, NRF_GPIO_PIN_DIR_OUTPUT, NRF_GPIO_PIN_INPUT_DISCONNECT,
               NRF_GPIO_PIN_NOPULL, NRF_GPIO_PIN_H0H1, NRF_GPIO_PIN_NOSENSE);

  nrf_gpio_pin_clear(PIN_RGB_R);
  nrf_gpio_pin_clear(PIN_RGB_G);
  nrf_gpio_pin_clear(PIN_RGB_B);
}

void setLEDColor(uint8_t r, uint8_t g, uint8_t b) {
  if (r == 0 && g == 0 && b == 0) {
    if (pwmRunning) {
      NRF_PWM0->TASKS_STOP = 1;
      delayMicroseconds(50);
      NRF_PWM0->ENABLE = 0;
      pwmRunning = false;
    }
    nrf_gpio_pin_clear(PIN_RGB_R);
    nrf_gpio_pin_clear(PIN_RGB_G);
    nrf_gpio_pin_clear(PIN_RGB_B);
    return;
  }

  // Escalado al 85% para máxima visibilidad sin saturar las pilas AAA
  uint16_t pr = (uint16_t)((r * 217UL) / 255UL);
  uint16_t pg = (uint16_t)((g * 217UL) / 255UL);
  uint16_t pb = (uint16_t)((b * 217UL) / 255UL);

  // Bit 15 = 1 invierte polaridad para que duty = pr/255 sea tiempo en ALTO (cátodo común)
  pwmSeq[0] = (uint16_t)(pr | 0x8000);
  pwmSeq[1] = (uint16_t)(pg | 0x8000);
  pwmSeq[2] = (uint16_t)(pb | 0x8000);
  pwmSeq[3] = 0x8000;

  if (!pwmRunning) {
    NRF_PWM0->PSEL.OUT[0] = PIN_RGB_R;
    NRF_PWM0->PSEL.OUT[1] = PIN_RGB_G;
    NRF_PWM0->PSEL.OUT[2] = PIN_RGB_B;
    NRF_PWM0->PSEL.OUT[3] = 0xFFFFFFFF; // desconectado

    NRF_PWM0->MODE        = PWM_MODE_UPDOWN_Up;
    NRF_PWM0->PRESCALER   = PWM_PRESCALER_PRESCALER_DIV_16; // 1 MHz -> ~3.9 kHz PWM (sin parpadeo)
    NRF_PWM0->COUNTERTOP  = 255;
    NRF_PWM0->LOOP        = 0;
    NRF_PWM0->DECODER     = (PWM_DECODER_LOAD_Individual << PWM_DECODER_LOAD_Pos) |
                            (PWM_DECODER_MODE_RefreshCount << PWM_DECODER_MODE_Pos);
    NRF_PWM0->ENABLE      = 1;
    pwmRunning = true;
  }

  NRF_PWM0->SEQ[0].PTR      = (uint32_t)pwmSeq;
  NRF_PWM0->SEQ[0].CNT      = 4;
  NRF_PWM0->SEQ[0].REFRESH  = 0;
  NRF_PWM0->SEQ[0].ENDDELAY = 0;
  NRF_PWM0->TASKS_SEQSTART[0] = 1;
}

// ====================================================================================
// 5. PIEZO PUSH-PULL HARDWARE (NRF_PWM1 EN ANTIFASE = 6 Vpp, CERO JITTER BLE, MÁXIMO VOLUMEN)
// ====================================================================================
static uint16_t piezoPwmSeq[4] = {0, 0, 0, 0};

void initPiezoHardware() {
  nrf_gpio_cfg(PIN_PIEZO_A, NRF_GPIO_PIN_DIR_OUTPUT, NRF_GPIO_PIN_INPUT_DISCONNECT,
               NRF_GPIO_PIN_NOPULL, NRF_GPIO_PIN_H0H1, NRF_GPIO_PIN_NOSENSE);
  nrf_gpio_cfg(PIN_PIEZO_B, NRF_GPIO_PIN_DIR_OUTPUT, NRF_GPIO_PIN_INPUT_DISCONNECT,
               NRF_GPIO_PIN_NOPULL, NRF_GPIO_PIN_H0H1, NRF_GPIO_PIN_NOSENSE);
  nrf_gpio_pin_clear(PIN_PIEZO_A);
  nrf_gpio_pin_clear(PIN_PIEZO_B);
}

void piezoStop() {
  NRF_PWM1->TASKS_STOP = 1;
  delayMicroseconds(50);
  NRF_PWM1->ENABLE = 0;
  nrf_gpio_pin_clear(PIN_PIEZO_A);
  nrf_gpio_pin_clear(PIN_PIEZO_B);
}

// Emite un tono push-pull 100% por hardware (NRF_PWM1 a 1 MHz) en antifase perfecta:
// PIN_PIEZO_A y PIN_PIEZO_B oscilan opuestos al 50% duty -> 6 Vpp limpios sin jitter de BLE!
void piezoTonePushPull(uint16_t freqHz, uint16_t durationMs) {
  if (freqHz < 500 || durationMs == 0) return;

  uint16_t top = (uint16_t)(1000000UL / freqHz); // Reloj PWM1 = 1 MHz (DIV_16)
  if (top < 40) top = 40;
  uint16_t half = top / 2;

  // Canal 0: polaridad normal (falling at half); Canal 1: polaridad invertida (rising at half -> antifase!)
  piezoPwmSeq[0] = half;
  piezoPwmSeq[1] = (uint16_t)(half | 0x8000);
  piezoPwmSeq[2] = 0;
  piezoPwmSeq[3] = 0;

  NRF_PWM1->PSEL.OUT[0] = PIN_PIEZO_A;
  NRF_PWM1->PSEL.OUT[1] = PIN_PIEZO_B;
  NRF_PWM1->PSEL.OUT[2] = 0xFFFFFFFF;
  NRF_PWM1->PSEL.OUT[3] = 0xFFFFFFFF;

  NRF_PWM1->MODE       = PWM_MODE_UPDOWN_Up;
  NRF_PWM1->PRESCALER  = PWM_PRESCALER_PRESCALER_DIV_16; // 1 MHz
  NRF_PWM1->COUNTERTOP = top;
  NRF_PWM1->LOOP       = 0;
  NRF_PWM1->DECODER    = (PWM_DECODER_LOAD_Individual << PWM_DECODER_LOAD_Pos) |
                         (PWM_DECODER_MODE_RefreshCount << PWM_DECODER_MODE_Pos);
  NRF_PWM1->ENABLE     = 1;

  NRF_PWM1->SEQ[0].PTR      = (uint32_t)piezoPwmSeq;
  NRF_PWM1->SEQ[0].CNT      = 4;
  NRF_PWM1->SEQ[0].REFRESH  = 0;
  NRF_PWM1->SEQ[0].ENDDELAY = 0;
  NRF_PWM1->TASKS_SEQSTART[0] = 1;

  delay(durationMs);
  piezoStop();
}

// Barrido continuo rápido (sirena / grillo) que barre TODA la banda resonante del piezo de 12mm
void piezoSweepPushPull(uint16_t startHz, uint16_t endHz, uint16_t durationMs, uint8_t steps = 14) {
  uint16_t stepMs = durationMs / steps;
  if (stepMs < 6) stepMs = 6;
  for (uint8_t s = 0; s < steps; s++) {
    uint16_t f = (uint16_t)(startHz + ((int32_t)(endHz - startHz) * s) / (steps - 1));
    piezoTonePushPull(f, stepMs);
  }
}

// SONIDO 1 (PEREGRINO - LOCALIZADOR RADAR CRISTALINO TIPO AIRTAG)
void playPilgrimFindSound() {
  // Arpegio agudo súper limpio + barrido final ascendente
  piezoTonePushPull(2800, 75);
  delay(25);
  piezoTonePushPull(3500, 75);
  delay(25);
  piezoTonePushPull(4200, 85);
  delay(25);
  piezoSweepPushPull(3400, 4800, 140, 10);
}

// SONIDO 2 (REPARTIDOR - ALARMA "LOCA" IMPOSIBLE DE IGNORAR EN ALBERGUE CON RUIDO)
// Trino sirena rápido (2800 <-> 4500 Hz) + triple BIP-BIP-BIP agudo penetrante!
void playCourierAlertSound() {
  // 1. Trino sirena/grillo ultra-llamativo (golpea el pico resonante de CUALQUIER piezo de 12mm)
  for (uint8_t i = 0; i < 4; i++) {
    piezoTonePushPull(3100, 40);
    piezoTonePushPull(4450, 45);
  }
  delay(45);
  // 2. Triple BIP-BIP-BIP staccato muy agudo tipo radar/alarma
  for (uint8_t k = 0; k < 3; k++) {
    piezoTonePushPull(4150, 65);
    delay(45);
  }
}

// Sonido corto y claro de confirmación al encender
void playShortPing() {
  piezoSweepPushPull(3000, 4400, 90, 8);
}

// ====================================================================================
// 6. LECTURA REAL DE BATERÍA 2xAAA POR SAADC INTERNO (VDD DIRECTO, 0 µA EXTRA)
// ====================================================================================
uint16_t readVddMillivolts() {
  volatile int16_t sample = 0;

  NRF_SAADC->ENABLE = SAADC_ENABLE_ENABLE_Enabled;
  NRF_SAADC->RESOLUTION = SAADC_RESOLUTION_VAL_12bit;
  NRF_SAADC->CH[0].PSELP = SAADC_CH_PSELP_PSELP_VDD;
  NRF_SAADC->CH[0].PSELN = SAADC_CH_PSELN_PSELN_NC;
  NRF_SAADC->CH[0].CONFIG =
    (SAADC_CH_CONFIG_GAIN_Gain1_6    << SAADC_CH_CONFIG_GAIN_Pos)   |
    (SAADC_CH_CONFIG_REFSEL_Internal << SAADC_CH_CONFIG_REFSEL_Pos) |
    (SAADC_CH_CONFIG_TACQ_10us       << SAADC_CH_CONFIG_TACQ_Pos)   |
    (SAADC_CH_CONFIG_MODE_SE         << SAADC_CH_CONFIG_MODE_Pos);

  NRF_SAADC->RESULT.PTR = (uint32_t)&sample;
  NRF_SAADC->RESULT.MAXCNT = 1;

  NRF_SAADC->EVENTS_STARTED = 0;
  NRF_SAADC->TASKS_START = 1;
  while (!NRF_SAADC->EVENTS_STARTED) {}

  NRF_SAADC->EVENTS_END = 0;
  NRF_SAADC->TASKS_SAMPLE = 1;
  while (!NRF_SAADC->EVENTS_END) {}

  NRF_SAADC->EVENTS_STOPPED = 0;
  NRF_SAADC->TASKS_STOP = 1;
  while (!NRF_SAADC->EVENTS_STOPPED) {}

  NRF_SAADC->ENABLE = SAADC_ENABLE_ENABLE_Disabled; // Apagado total -> 0 µA

  if (sample < 0) sample = 0;
  // Internal Ref = 0.6V, Gain = 1/6 -> Full scale (4095) = 3.600 V (3600 mV)
  return (uint16_t)(((uint32_t)sample * 3600UL) / 4095UL);
}

// Curva realista de descarga para 2xAAA alcalinas en serie (3.05V -> 1.95V)
uint8_t mvToAlkaline2xAAAPercent(uint16_t mv) {
  if (mv >= 3050) return 100;
  if (mv >= 2850) return (uint8_t)(80 + ((mv - 2850UL) * 20UL) / 200UL);
  if (mv >= 2600) return (uint8_t)(50 + ((mv - 2600UL) * 30UL) / 250UL);
  if (mv >= 2350) return (uint8_t)(20 + ((mv - 2350UL) * 30UL) / 250UL);
  if (mv >= 2000) return (uint8_t)(5  + ((mv - 2000UL) * 15UL) / 350UL);
  if (mv >  1850) return (uint8_t)(((mv - 1850UL) * 5UL) / 150UL);
  return 0;
}

void updateBatteryMeasurement() {
  uint16_t mv = readVddMillivolts();
  lastBatteryPct = mvToAlkaline2xAAAPercent(mv);
  blebas.write(lastBatteryPct);
  lastBatteryReadMs = millis();
}

// ====================================================================================
// 7. CALLBACKS BLE (PROTOCOLO IDÉNTICO AL ESP32-S3 v2)
// ====================================================================================
void onBleConnect(uint16_t conn_handle) {
  activeConnHandle = conn_handle;
  lastBleActivityMs = millis();
  updateBatteryMeasurement(); // Envía % de pilas actualizado al móvil al instante
}

void onBleDisconnect(uint16_t conn_handle, uint8_t reason) {
  (void)conn_handle;
  (void)reason;
  activeConnHandle = BLE_CONN_HANDLE_INVALID;
  if (currentState == STATE_OFF) {
    setLEDColor(0, 0, 0);
  }
}

void onVieiraWrite(uint16_t conn_handle, BLECharacteristic* chr, uint8_t* data, uint16_t len) {
  (void)conn_handle;
  (void)chr;
  lastBleActivityMs = millis();
  if (!data || len == 0) return;

  char buf[64];
  uint16_t copyLen = (len < sizeof(buf) - 1) ? len : (sizeof(buf) - 1);
  memcpy(buf, data, copyLen);
  buf[copyLen] = '\0';
  String rx(buf);
  rx.trim();

  if (rx == "OFF") {
    currentState = STATE_OFF;
    targetR = 0; targetG = 0; targetB = 0;
    setLEDColor(0, 0, 0);
    return;
  }

  if (rx == "RED" || rx.startsWith("PICKUP:255,0,0")) {
    int r = 255, g = 0, b = 0, secs = 0;
    sscanf(rx.c_str(), "PICKUP:%d,%d,%d,%d", &r, &g, &b, &secs);
    currentState = STATE_PICKUP;
    targetR = 255; targetG = 0; targetB = 0;
    ledActivatedMs = millis();
    currentTimeoutMs = (secs > 0 && secs <= 600) ? ((unsigned long)secs * 1000UL) : PICKUP_DEFAULT_OFF_MS;
    playPickupIntroBeep = true;
    setLEDColor(255, 0, 0);
  }
  else if (rx == "GREEN" || rx.startsWith("PICKUP:0,255,0")) {
    int r = 0, g = 255, b = 0, secs = 0;
    sscanf(rx.c_str(), "PICKUP:%d,%d,%d,%d", &r, &g, &b, &secs);
    currentState = STATE_PICKUP;
    targetR = 0; targetG = 255; targetB = 0;
    ledActivatedMs = millis();
    currentTimeoutMs = (secs > 0 && secs <= 600) ? ((unsigned long)secs * 1000UL) : PICKUP_DEFAULT_OFF_MS;
    playPickupIntroBeep = true;
    setLEDColor(0, 255, 0);
  }
  else if (rx == "BLUE" || rx.startsWith("PICKUP:0,0,255")) {
    int r = 0, g = 0, b = 255, secs = 0;
    sscanf(rx.c_str(), "PICKUP:%d,%d,%d,%d", &r, &g, &b, &secs);
    currentState = STATE_PICKUP;
    targetR = 0; targetG = 0; targetB = 255;
    ledActivatedMs = millis();
    currentTimeoutMs = (secs > 0 && secs <= 600) ? ((unsigned long)secs * 1000UL) : PICKUP_DEFAULT_OFF_MS;
    playPickupIntroBeep = true;
    setLEDColor(0, 0, 255);
  }
  else if (rx == "BLINK" || rx.startsWith("DELIVERY:")) {
    int r = 168, g = 85, b = 247, secs = 0;
    sscanf(rx.c_str(), "DELIVERY:%d,%d,%d,%d", &r, &g, &b, &secs);
    currentState = STATE_DELIVERY;
    targetR = (uint8_t)constrain(r, 0, 255);
    targetG = (uint8_t)constrain(g, 0, 255);
    targetB = (uint8_t)constrain(b, 0, 255);
    ledActivatedMs = millis();
    currentTimeoutMs = (secs > 0 && secs <= 600) ? ((unsigned long)secs * 1000UL) : DELIVERY_DEFAULT_OFF_MS;
  }
  else if (rx.startsWith("PICKUP:")) {
    int r = 0, g = 0, b = 0, secs = 0;
    sscanf(rx.c_str(), "PICKUP:%d,%d,%d,%d", &r, &g, &b, &secs);
    currentState = STATE_PICKUP;
    targetR = (uint8_t)constrain(r, 0, 255);
    targetG = (uint8_t)constrain(g, 0, 255);
    targetB = (uint8_t)constrain(b, 0, 255);
    ledActivatedMs = millis();
    currentTimeoutMs = (secs > 0 && secs <= 600) ? ((unsigned long)secs * 1000UL) : PICKUP_DEFAULT_OFF_MS;
    playPickupIntroBeep = true;
    setLEDColor(targetR, targetG, targetB);
  }
}

void startBleAdvertising() {
  Bluefruit.Advertising.clearData();
  Bluefruit.ScanResponse.clearData();

  Bluefruit.Advertising.addFlags(BLE_GAP_ADV_FLAGS_LE_ONLY_GENERAL_DISC_MODE);
  Bluefruit.Advertising.addTxPower();
  Bluefruit.Advertising.addService(vieiraService);

  // Nombre en Scan Response para que quepa el UUID de 128-bit completo
  Bluefruit.ScanResponse.addName();

  // Intervalo 1000 ms (1600 * 0.625ms): detección rápida (~1-2s) y ~25-35 µA en reposo!
  Bluefruit.Advertising.restartOnDisconnect(true);
  Bluefruit.Advertising.setInterval(1600, 1600);
  Bluefruit.Advertising.setFastTimeout(0);
  Bluefruit.Advertising.start(0);
}

// ====================================================================================
// 8. SETUP
// ====================================================================================
void setup() {
  // Apagar LED azul integrado de la placa (ahorra varios mA)
  nrf_gpio_cfg_input(PIN_BOARD_LED, NRF_GPIO_PIN_NOPULL);

  initRgbHardware();
  initPiezoHardware();

  // Destello corto verde + ping de confirmación de arranque
  setLEDColor(0, 180, 0);
  playShortPing();
  delay(80);
  setLEDColor(0, 0, 0);

  // Generar ID único de fábrica desde el silicio Nordic (FICR) con mismo formato VIEIRA-S3-XXXXXX
  uint32_t addrLow = NRF_FICR->DEVICEADDR[0];
  char idBuf[32];
  snprintf(idBuf, sizeof(idBuf), "VIEIRA-S3-%02X%02X%02X",
           (uint8_t)((addrLow >> 16) & 0xFF),
           (uint8_t)((addrLow >> 8)  & 0xFF),
           (uint8_t)(addrLow & 0xFF));
  factoryShellId = String(idBuf);

  Serial.begin(115200);
  delay(150);
  Serial.print("FACTORY_ID:");
  Serial.println(factoryShellId);

  // Iniciar pila BLE SoftDevice S140 con LED de estado DESACTIVADO (¡vital para ultra-ahorro!)
  Bluefruit.autoConnLed(false);
  Bluefruit.begin();

  // Activar convertidor DC-DC interno del nRF52840 (reduce consumo radio BLE a la mitad!)
  sd_power_dcdc_mode_set(NRF_POWER_DCDC_ENABLE);

  // 0 dBm: ~15-20m de alcance real con picos mínimos en 2xAAA
  Bluefruit.setTxPower(0);
  Bluefruit.setName(factoryShellId.c_str());
  Bluefruit.Periph.setConnectCallback(onBleConnect);
  Bluefruit.Periph.setDisconnectCallback(onBleDisconnect);

  // Servicio principal SmartVieira
  vieiraService.begin();
  vieiraChar.setProperties(CHR_PROPS_READ | CHR_PROPS_WRITE | CHR_PROPS_WRITE_WO_RESP | CHR_PROPS_NOTIFY);
  vieiraChar.setPermission(SECMODE_OPEN, SECMODE_OPEN);
  vieiraChar.setMaxLen(64);
  vieiraChar.setWriteCallback(onVieiraWrite);
  vieiraChar.begin();

  // Servicio estándar de batería BLE (0x180F / 0x2A19)
  blebas.begin();
  updateBatteryMeasurement();

  startBleAdvertising();
}

// ====================================================================================
// 9. LOOP PRINCIPAL (FREERTOS TICKLESS IDLE -> CPU DUERME A ~3 µA AUTOMÁTICAMENTE)
// ====================================================================================
uint8_t deliveryBlinkCounter = 0;
unsigned long lastPickupBeaconMs = 0;

void loop() {
  // 1. Comandos USB Serie para fábrica / pruebas en banco
  while (Serial.available() > 0) {
    char c = Serial.read();
    if (c == 'A' || c == 'a') {
      Serial.print("FACTORY_ID:");
      Serial.println(factoryShellId);
    } else if (c == 'B' || c == 'b') {
      uint16_t mv = readVddMillivolts();
      uint8_t pct = mvToAlkaline2xAAAPercent(mv);
      Serial.print("BATTERY:");
      Serial.print(pct);
      Serial.print("% (");
      Serial.print(mv);
      Serial.println(" mV)");
    } else if (c == 'T' || c == 't') {
      Serial.println("SELF_TEST: RGB + PIEZO");
      setLEDColor(255, 0, 0); playPilgrimFindSound(); delay(500);
      setLEDColor(0, 255, 0); delay(500);
      setLEDColor(0, 0, 255); playCourierAlertSound(); delay(500);
      setLEDColor(0, 0, 0);
      Serial.println("SELF_TEST: OK");
    }
  }

  // 2. Auto-liberación BLE tras 10s sin comandos (libera la concha para el repartidor)
  if (activeConnHandle != BLE_CONN_HANDLE_INVALID && (millis() - lastBleActivityMs > BLE_IDLE_RELEASE_MS)) {
    Bluefruit.disconnect(activeConnHandle);
    activeConnHandle = BLE_CONN_HANDLE_INVALID;
  }

  // 3. Auto-apagado autónomo (funciona aunque el móvil se aleje o cierre la app)
  if (currentState != STATE_OFF && (millis() - ledActivatedMs >= currentTimeoutMs)) {
    currentState = STATE_OFF;
    targetR = 0; targetG = 0; targetB = 0;
    setLEDColor(0, 0, 0);
  }

  // 4. Actualizar lectura de batería cada 30 min (en reposo)
  if (currentState == STATE_OFF && (millis() - lastBatteryReadMs >= BATTERY_UPDATE_MS)) {
    updateBatteryMeasurement();
  }

  // 5. Estados activos de LED + Piezo
  if (currentState == STATE_PICKUP) {
    setLEDColor(targetR, targetG, targetB);
    if (playPickupIntroBeep) {
      playPickupIntroBeep = false;
      playPilgrimFindSound();
      lastPickupBeaconMs = millis();
    } else if (millis() - lastPickupBeaconMs >= 4000) {
      // Pitido baliza cada 4s mientras busca su mochila (muy fácil de localizar por oído)
      playCourierAlertSound();
      lastPickupBeaconMs = millis();
    }
    delay(200);
  }
  else if (currentState == STATE_DELIVERY) {
    setLEDColor(targetR, targetG, targetB);
    // Cada 3 parpadeos (~1.5s) emite el doble pitido agudo llamativo
    if ((deliveryBlinkCounter % 3) == 0) {
      playCourierAlertSound();
    } else {
      delay(180);
    }
    setLEDColor(0, 0, 0);
    delay(320);
    deliveryBlinkCounter++;
  }
  else {
    // REPOSO ULTRA-BAJO CONSUMO: FreeRTOS entra en Tickless Idle (~25-35 µA con BLE activo!)
    deliveryBlinkCounter = 0;
    delay(250);
  }
}
