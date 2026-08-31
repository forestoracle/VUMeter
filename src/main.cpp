#include "VUMeter.h"

// Конфигурация оборудования
#define LED_PIN     6
#define NUM_LEDS    30
#define AUDIO_PIN   26

// Экземпляр VU-метра.
// Чипсет (WS2812B) и порядок цветов (GRB) используются по умолчанию,
// при необходимости их можно указать: VUMeter<LED_PIN, GRB, WS2812B>.
VUMeter<LED_PIN> vuMeter(NUM_LEDS, AUDIO_PIN);

void setup() {
  Serial.begin(115200);
  vuMeter.begin();
}

void loop() {
  vuMeter.update();
}