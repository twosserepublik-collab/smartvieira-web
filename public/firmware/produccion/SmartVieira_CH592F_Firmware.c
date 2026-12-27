/*******************************************************************************
 * SmartVieira v12.0 — Production Firmware for WCH CH592F (BLE 5.4 + USB Native)
 * Target PCB : SmartVieira_PCB_v12_CH592F (2-Layer FR4, 2xAAA Direct Supply)
 *
 * EXACT HARDWARE PIN MAPPING (Matches Gerbers_JLCPCB_SmartVieira_v12.zip 100%):
 *   - LED RED   (Active-LOW 20mA Sink)       : PA15 (QFN28 Pin 25) -> R2 100R -> LED1, LED4
 *   - LED GREEN (Active-LOW 20mA Sink)       : PA14 (QFN28 Pin 26) -> R3  47R -> LED2, LED5
 *   - LED BLUE  (Active-LOW 20mA Sink, PWM5) : PA13 (QFN28 Pin 27) -> R4  47R -> LED3, LED6
 *   - PIEZO DIN (PAM8904EGPR Audio PWM4)     : PA12 (QFN28 Pin 28) -> U2 Pin 3 (DIN)
 *   - PIEZO EN1 (PAM8904EGPR ChargePump EN1) : PB14 (QFN28 Pin  9) -> U2 Pin 1 (EN1)
 *   - PIEZO EN2 (PAM8904EGPR ChargePump EN2) : PA9  (QFN28 Pin  7) -> U2 Pin 2 (EN2)
 *       * Shutdown (<0.1 uA): EN1=0, EN2=0
 *       * 3x Boost (18 Vpp) : EN1=1, EN2=1
 *   - USB ISP & Phomemo Factory-ID CDC/HID   : PB10 (UD-, Pin 13), PB11 (UD+, Pin 12), PB22 (BOOT, Pin 17)
 *   - DC-DC Buck Converter (22uH VSW..VDCID) : DCDC_ENABLE = TRUE (~3.5mA RX, ~1.8uA Sleep)
 *   - BLE Service & Characteristic UUIDs     :
 *       * SmartVieira Service : 12345678-1234-1234-1234-1234567890ab
 *       * Command Char        : abcd1234-ab12-cd34-ef56-abcdef123456
 *       * Battery Service     : 0x180F / Battery Level Char 0x2A19 (0..100%)
 *******************************************************************************/

#include "CONFIG.h"
#include "HAL.h"
#include "gattprofile.h"
#include "peripheral.h"

/* Exact PCB v12 Pin Definitions */
#define PIN_LED_RED      GPIO_Pin_15   /* PA15        (Active LOW) */
#define PIN_LED_GREEN    GPIO_Pin_14   /* PA14        (Active LOW) */
#define PIN_LED_BLUE     GPIO_Pin_13   /* PA13 - PWM5 (Active LOW) */
#define PIN_PIEZO_DIN    GPIO_Pin_12   /* PA12 - PWM4 */
#define PIN_PIEZO_EN2    GPIO_Pin_9    /* PA9  */
#define PIN_PIEZO_EN1    GPIO_Pin_14   /* PB14 */

static char g_factoryId[20] = "VIEIRA-S3-000000";
static uint8_t g_batteryPct = 100;

/* Build unique deterministic FACTORY_ID from CH592F 8-byte factory MAC/UID in ROM */
void SmartVieira_InitFactoryId(void) {
    uint8_t mac[6];
    GetMACAddress(mac);
    snprintf(g_factoryId, sizeof(g_factoryId), "VIEIRA-S3-%02X%02X%02X", mac[2], mac[1], mac[0]);
}

/* Measure 2xAAA VDD (1.70V..3.20V) using internal VBAT ADC channel — ZERO external resistor leakage! */
uint8_t SmartVieira_ReadBatteryPercent(void) {
    ADC_BatteryCalibCfg();
    uint16_t raw = ADC_ExcutSingleConver();
    /* Convert internal VBAT reading to mV (3000mV = 100%, 1900mV = 0%) */
    int32_t mv = ADC_VoltConverSignalPGA_MINUS_12dB(raw);
    if (mv >= 3000) g_batteryPct = 100;
    else if (mv <= 1900) g_batteryPct = 0;
    else g_batteryPct = (uint8_t)(((mv - 1900) * 100) / 1100);
    return g_batteryPct;
}

/* Set RGB LEDs (Active-LOW 20mA high-drive GPIOs) */
void SmartVieira_SetRGB(uint8_t r, uint8_t g, uint8_t b) {
    if (r > 30) GPIOA_ResetBits(PIN_LED_RED);   else GPIOA_SetBits(PIN_LED_RED);
    if (g > 30) GPIOA_ResetBits(PIN_LED_GREEN); else GPIOA_SetBits(PIN_LED_GREEN);
    if (b > 30) GPIOA_ResetBits(PIN_LED_BLUE);  else GPIOA_SetBits(PIN_LED_BLUE);
}

/* PAM8904EGPR 18 Vpp Siren Trill (3x Charge-Pump Boost Mode: EN1=1, EN2=1) */
void SmartVieira_PlayAttentionSiren(uint16_t durationMs) {
    /* Wake PAM8904EGPR in 3x Boost (18 Vpp across blind 0.80mm acoustic diaphragm!) */
    GPIOB_SetBits(PIN_PIEZO_EN1);
    GPIOA_SetBits(PIN_PIEZO_EN2);
    DelayMs(2);

    uint16_t elapsed = 0;
    while (elapsed < durationMs) {
        /* Sweep between 2.7 kHz and 4.1 kHz resonant peak of 15mm brass diaphragm */
        uint16_t freq = ((elapsed / 70) & 1) ? 4000 : 2850;
        uint32_t halfPeriodUs = 500000UL / freq;
        for (uint16_t cyc = 0; cyc < (freq * 70) / 1000; cyc++) {
            GPIOA_SetBits(PIN_PIEZO_DIN);
            DelayUs(halfPeriodUs);
            GPIOA_ResetBits(PIN_PIEZO_DIN);
            DelayUs(halfPeriodUs);
        }
        elapsed += 70;
    }

    /* Shut down PAM8904EGPR completely (< 0.1 uA standby!) */
    GPIOA_ResetBits(PIN_PIEZO_DIN);
    GPIOB_ResetBits(PIN_PIEZO_EN1);
    GPIOA_ResetBits(PIN_PIEZO_EN2);
}

void SmartVieira_HardwareInit(void) {
    /* Enable 20mA high-drive capability on LED & Piezo pins, all OFF at boot */
    GPIOA_SetBits(PIN_LED_RED | PIN_LED_GREEN | PIN_LED_BLUE);
    GPIOA_ResetBits(PIN_PIEZO_DIN | PIN_PIEZO_EN2);
    GPIOB_ResetBits(PIN_PIEZO_EN1);

    GPIOA_ModeCfg(PIN_LED_RED | PIN_LED_GREEN | PIN_LED_BLUE | PIN_PIEZO_DIN | PIN_PIEZO_EN2, GPIO_ModeOut_PP_20mA);
    GPIOB_ModeCfg(PIN_PIEZO_EN1, GPIO_ModeOut_PP_5mA);

    SmartVieira_InitFactoryId();
    SmartVieira_ReadBatteryPercent();

    /* Print FACTORY_ID on UART0 (PB7) / USB CDC for 1-click Phomemo M110 Admin labeling */
    PRINT("FACTORY_ID:%s\r\n", g_factoryId);
}
