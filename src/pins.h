// Deskbot pin map for everything that is not the display (display pins live in
// display_config.h). Keep this in sync with the pin map in the project doc.
//
// Rules: no Wi-Fi/Bluetooth, never GPIO 35/36/37 (octal PSRAM), avoid the
// strapping pins 0/3/45/46.
#pragma once
#include <Arduino.h>

namespace pins {

// Phase 3, step 1: head touch pad (copper tape) on a touch-capable pin.
constexpr uint8_t TOUCH_HEAD = 14;

// Phase 3, step 2: I2C bus shared by the GY-87 and the three VL53L0X sensors.
constexpr uint8_t I2C_SDA = 8;
constexpr uint8_t I2C_SCL = 9;
// 100 kHz: with four boards and long jumper/ribbon wires on the bus, 400 kHz
// gave dropouts (front sensor going silent, a false "dropped") on 7 Dec.
constexpr uint32_t I2C_HZ = 100000;

// Phase 3, step 3: XSHUT lines so the VL53L0X sensors can be given their own
// I2C addresses at boot. The front sensor needs no XSHUT pin: it is the last
// one left at the default address.
constexpr uint8_t XSHUT_CLIFF_LEFT = 15;
constexpr uint8_t XSHUT_CLIFF_RIGHT = 21;

// Arm servo used in the Phase 1 servo test.
constexpr uint8_t SERVO_LEFT = 4;

// ---- Planned pins (pin plan DECIDED 7 Dec 2026, not wired yet) -------------
// 15 more pins are needed but only 12 were free, so:
//   1. the microphone shares the speaker amp's I2S clock wires (BCLK, LRC),
//      both running at 16 kHz -> the mic needs only its data pin
//   2. display RT goes to 3V3 and the library resets it in software -> frees 18
//   3. no SD card -> frees 13
// The board's RGB LED (a WS2812) sits on GPIO 48 (led_test, 7 Dec: it blinked
// green). Any signal on 48 would set it to random colours, and it keeps the
// last one lit, so 48 is left to the LED and the right encoder moved to 7.
constexpr uint8_t RGB_LED = 48;  // drive with neopixelWrite(RGB_LED, r, g, b)

// Phase 4: power
constexpr uint8_t BATTERY_ADC = 1;   // battery voltage through a divider (ADC1)
constexpr uint8_t USB_DETECT = 2;    // USB VBUS through a divider (plugged in?)

// Phase 5: wheels (DRV8833 + one encoder channel per wheel)
constexpr uint8_t MOTOR_L_IN1 = 38;
constexpr uint8_t MOTOR_L_IN2 = 39;
constexpr uint8_t MOTOR_R_IN1 = 40;
constexpr uint8_t MOTOR_R_IN2 = 41;
constexpr uint8_t ENCODER_L = 47;
constexpr uint8_t ENCODER_R = 7;   // was 48 (the RGB LED's pin)

// Phase 6: right arm
constexpr uint8_t SERVO_RIGHT = 42;

// Phase 9: sound (MAX98357 amp) + later the INMP441 mic, sharing the clocks
constexpr uint8_t I2S_BCLK = 5;
constexpr uint8_t I2S_LRC = 6;
constexpr uint8_t I2S_AMP_DIN = 13;  // was reserved for the SD card
constexpr uint8_t I2S_MIC_SD = 18;   // free once display RT is tied to 3V3

// No spare GPIO left: 7 went to the right encoder. If one is ever needed, the
// RGB LED pin (48) can be taken back for a job where the LED doesn't matter.

}  // namespace pins
