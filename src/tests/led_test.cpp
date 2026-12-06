// Pin plan check: which pin drives the board's RGB LED, 38 or 48?
//
// The LED's pin can't be used for motors or encoders without the LED
// flickering, so we need to know which one it is. This lights the LED on
// GPIO 38 (red) for 2 s, then GPIO 48 (green) for 2 s, and repeats.
// Watch the little RGB LED next to the module and see which colour shows up.
//
// Build it with the "led_test" environment. Nothing needs wiring.

#include <Arduino.h>

void setup() {
  Serial.begin(115200);
  delay(2000);
  Serial.println("\nRGB LED test: RED = GPIO 38, GREEN = GPIO 48.");
}

void loop() {
  Serial.println("Trying GPIO 38 (red)...");
  neopixelWrite(38, 40, 0, 0);
  delay(2000);
  neopixelWrite(38, 0, 0, 0);

  Serial.println("Trying GPIO 48 (green)...");
  neopixelWrite(48, 0, 40, 0);
  delay(2000);
  neopixelWrite(48, 0, 0, 0);
}
