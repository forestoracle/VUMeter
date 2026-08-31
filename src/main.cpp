#include <FastLED.h>

#define LED_PIN     6          
#define NUM_LEDS    30         
#define AUDIO_PIN   26         
#define LED_TYPE    WS2812B
#define COLOR_ORDER GRB

CRGB leds[NUM_LEDS];

#define SAMPLE_WINDOW 30       
unsigned int sample;

// Переменные для пиковой точки
int peakLed = 0;
int peakHoldTime = 25;         
int peakHoldCount = 0;

// === НАСТРОЙКИ АВТОПОДСТРОЙКИ (AGC) ===
#define NOISE_FLOOR 60         // Порог шума (минимальный размах сигнала в тишине)
float currentMax = 500.0;      // Стартовое верхнее значение (подстроится само)
float decayRate = 0.05;        // Скорость падения верхней планки (чем меньше, тем медленнее затухает)
unsigned long lastDecayTime = 0;
#define DECAY_INTERVAL 100     // Интервал перерасчета чувствительности (в мс)

void setup() {
  analogReadResolution(12);
  FastLED.addLeds<LED_TYPE, LED_PIN, COLOR_ORDER>(leds, NUM_LEDS).setCorrection(TypicalLEDStrip);
  FastLED.setBrightness(64);   
  Serial.begin(115200);
}

void loop() {
  unsigned long startMillis = millis();
  unsigned int peakToPeak = 0;
  unsigned int signalMax = 0;
  unsigned int signalMin = 4095; 

  // 1. Сбор амплитуды звука
  while (millis() - startMillis < SAMPLE_WINDOW) {
    sample = analogRead(AUDIO_PIN);
    if (sample < 4096) {
      if (sample > signalMax) signalMax = sample;
      else if (sample < signalMin) signalMin = sample;
    }
  }
  
  peakToPeak = signalMax - signalMin;  // Текущая амплитуда

  // Фильтруем фоновый шум
  if (peakToPeak < NOISE_FLOOR) {
    peakToPeak = 0;
  }

  // 2. ЛОГИКА AGC (Автоподстройка)
  // Если текущий пик выше исторического максимума, мгновенно поднимаем планку
  if (peakToPeak > currentMax) {
    currentMax = peakToPeak;
  }

  // Плавное уменьшение максимума со временем (чтобы адаптироваться к тихой музыке)
  if (millis() - lastDecayTime > DECAY_INTERVAL) {
    lastDecayTime = millis();
    if (currentMax > NOISE_FLOOR * 2) {
      currentMax -= decayRate * (currentMax - NOISE_FLOOR); 
    }
  }

  // Гарантируем, что диапазон регулирования не схлопнется до нуля
  if (currentMax < 200) currentMax = 200; 

  // 3. Масштабирование с динамической верхней границей (currentMax)
  int ledLevel = map(peakToPeak, NOISE_FLOOR, (int)currentMax, 0, NUM_LEDS);
  ledLevel = constrain(ledLevel, 0, NUM_LEDS);

  // 4. Отрисовка на ленте
  FastLED.clear();

  for (int i = 0; i < ledLevel; i++) {
    int hue = map(i, 0, NUM_LEDS - 1, 96, 0); 
    leds[i] = CHSV(hue, 255, 255);
  }

  // Падающий пик
  if (ledLevel >= peakLed) {
    peakLed = ledLevel;
    peakHoldCount = 0;
  } else {
    peakHoldCount++;
    if (peakHoldCount >= peakHoldTime) {
      if (peakLed > 0) peakLed--;
    }
  }

  if (peakLed > 0 && peakLed <= NUM_LEDS) {
    leds[peakLed - 1] = CRGB::White;
  }

  FastLED.show();
}