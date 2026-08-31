#pragma once

// ============================================================================
// VUMeter — переиспользуемый класс VU-метра на адресной LED-ленте.
//
// Зависимость: FastLED (fastled/FastLED@^3.10.3).
//
// Быстрый старт:
//   #include "VUMeter.h"
//
//   VUMeter<6> meter(30, 26);   // лента 30 светодиодов, пин данных 6, аудио 26
//
//   void setup() { meter.begin(); }
//   void loop()  { meter.update(); }
//
// Чипсет и порядок цветов задаются шаблонными параметрами:
//   VUMeter<6, GRB, WS2812B> meter(30, 26);
// ============================================================================

#include <FastLED.h>

// analogReadResolution() доступен не на всех ядрах Arduino.
#if defined(ARDUINO_ARCH_RP2040) || defined(ARDUINO_ARCH_ESP32)
#define VUMETER_HAS_ANALOG_RESOLUTION 1
#else
#define VUMETER_HAS_ANALOG_RESOLUTION 0
#endif

/// Настройки VU-метра (значения по умолчанию соответствуют исходному скетчу).
struct VUMeterConfig {
  uint8_t  brightness      = 64;     ///< Общая яркость ленты (0..255).
  uint16_t sampleWindowMs  = 30;     ///< Окно сэмплирования амплитуды, мс.
  uint16_t noiseFloor      = 60;     ///< Порог шума (размах сигнала в тишине).
  float    startMax        = 500.0f; ///< Стартовая верхняя граница AGC.
  float    decayRate       = 0.05f;  ///< Скорость затухания AGC (меньше = медленнее).
  uint16_t decayIntervalMs = 100;    ///< Интервал пересчёта AGC, мс.
  uint16_t minMax          = 200;    ///< Нижняя граница диапазона AGC.
  uint8_t  peakHoldTime    = 25;     ///< Задержка падающего пика (в итерациях).
  uint8_t  hueStart        = 96;     ///< Hue нижнего светодиода (зелёный).
  uint8_t  hueEnd          = 0;      ///< Hue верхнего светодиода (красный).
  uint8_t  adcBits         = 12;     ///< Разрядность АЦП для analogReadResolution().
};

/// Класс VU-метра.
///
/// @tparam DATA_PIN    пин данных ленты. Должен быть константой времени
///                     компиляции, потому что FastLED требует этого для addLeds().
/// @tparam COLOR_ORDER порядок цветов ленты (EOrder), по умолчанию GRB.
/// @tparam CHIPSET     класс чипсета ленты, по умолчанию WS2812B.
template<
    uint8_t DATA_PIN,
    EOrder COLOR_ORDER = GRB,
    template<uint8_t, EOrder> class CHIPSET = WS2812B>
class VUMeter {
public:
  /// @param numLeds  количество светодиодов в ленте.
  /// @param audioPin аналоговый пин, на который приходит аудиосигнал.
  VUMeter(uint16_t numLeds, uint8_t audioPin)
      : _numLeds(numLeds), _audioPin(audioPin) {}

  ~VUMeter() {
    delete[] _leds;
    _leds = nullptr;
  }

  /// Инициализация ленты и АЦП. Вызывать в setup().
  void begin() {
    if (_numLeds == 0) {
      return;
    }

    if (_leds == nullptr) {
      _leds = new CRGB[_numLeds];
    }

    FastLED.addLeds<CHIPSET, DATA_PIN, COLOR_ORDER>(_leds, _numLeds)
        .setCorrection(TypicalLEDStrip);
    FastLED.setBrightness(_cfg.brightness);
    FastLED.clear();

#if VUMETER_HAS_ANALOG_RESOLUTION
    analogReadResolution(_cfg.adcBits);
#endif

    resetState();
  }

  /// Полный цикл: сэмплирование + отрисовка. Вызывать в loop().
  void update() {
    render(readLevel());
  }

  /// Сэмплирует звук, применяет AGC и возвращает уровень (0..numLeds).
  uint16_t readLevel() {
    uint16_t peakToPeak = samplePeakToPeak();
    applyAGC(peakToPeak);
    _ledLevel = mapToLedLevel(peakToPeak);
    return _ledLevel;
  }

  /// Рисует заданный уровень на ленте (включая падающий пик).
  void render(uint16_t level) {
    if (_leds == nullptr) {
      return;
    }

    FastLED.clear();

    if (_numLeds > 1) {
      for (uint16_t i = 0; i < level; ++i) {
        uint8_t hue = map(i, 0, _numLeds - 1, _cfg.hueStart, _cfg.hueEnd);
        _leds[i] = CHSV(hue, 255, 255);
      }
    }

    updatePeak(level);
    if (_peakLed > 0 && _peakLed <= _numLeds) {
      _leds[_peakLed - 1] = CRGB::White;
    }

    FastLED.show();
  }

  /// Выключить ленту (очищает и сразу отправляет данные на ленту).
  void clear() {
    FastLED.clear(true);
  }

  // ---- Доступ к настройкам и состоянию --------------------------------

  /// Прямой доступ к конфигурации (можно менять поля "на лету").
  VUMeterConfig& config() { return _cfg; }
  void setConfig(const VUMeterConfig& cfg) { _cfg = cfg; }

  /// Сырой массив CRGB ленты (для продвинутого использования).
  CRGB* leds() { return _leds; }
  uint16_t numLeds() const { return _numLeds; }

  /// Последняя измеренная амплитуда (peak-to-peak после шумового порога).
  uint16_t peakToPeak() const { return _lastPeakToPeak; }
  /// Последний вычисленный уровень светодиодов (0..numLeds).
  uint16_t ledLevel() const { return _ledLevel; }
  /// Текущая верхняя граница AGC.
  float currentMax() const { return _currentMax; }

  /// Изменить яркость (обновляет и конфиг, и FastLED).
  void setBrightness(uint8_t brightness) {
    _cfg.brightness = brightness;
    FastLED.setBrightness(brightness);
  }

private:
  uint16_t samplePeakToPeak() {
    uint32_t start = millis();
    uint16_t signalMax = 0;
    uint16_t signalMin = (1u << _cfg.adcBits) - 1u;
    uint16_t sample;

    while (millis() - start < _cfg.sampleWindowMs) {
      sample = analogRead(_audioPin);
      if (sample < (1u << _cfg.adcBits)) {
        if (sample > signalMax) {
          signalMax = sample;
        } else if (sample < signalMin) {
          signalMin = sample;
        }
      }
    }

    uint16_t peakToPeak = signalMax - signalMin;
    if (peakToPeak < _cfg.noiseFloor) {
      peakToPeak = 0;
    }

    _lastPeakToPeak = peakToPeak;
    return peakToPeak;
  }

  void applyAGC(uint16_t peakToPeak) {
    if (peakToPeak > _currentMax) {
      _currentMax = peakToPeak;
    }

    if (millis() - _lastDecayTime > _cfg.decayIntervalMs) {
      _lastDecayTime = millis();
      if (_currentMax > _cfg.noiseFloor * 2) {
        _currentMax -= _cfg.decayRate * (_currentMax - _cfg.noiseFloor);
      }
    }

    if (_currentMax < _cfg.minMax) {
      _currentMax = _cfg.minMax;
    }
  }

  uint16_t mapToLedLevel(uint16_t peakToPeak) {
    int level = map(peakToPeak, _cfg.noiseFloor, (int)_currentMax, 0, _numLeds);
    level = constrain(level, 0, _numLeds);
    return (uint16_t)level;
  }

  void updatePeak(uint16_t level) {
    if (level >= _peakLed) {
      _peakLed = level;
      _peakHoldCount = 0;
    } else {
      ++_peakHoldCount;
      if (_peakHoldCount >= _cfg.peakHoldTime) {
        if (_peakLed > 0) {
          --_peakLed;
        }
      }
    }
  }

  void resetState() {
    _currentMax = _cfg.startMax;
    _lastDecayTime = millis();
    _peakLed = 0;
    _peakHoldCount = 0;
    _lastPeakToPeak = 0;
    _ledLevel = 0;
  }

  uint16_t _numLeds;
  uint8_t  _audioPin;
  CRGB*    _leds = nullptr;
  VUMeterConfig _cfg;

  uint16_t _lastPeakToPeak = 0;
  uint16_t _ledLevel = 0;
  int      _peakLed = 0;
  uint8_t  _peakHoldCount = 0;

  float    _currentMax = 500.0f;
  uint32_t _lastDecayTime = 0;
};

