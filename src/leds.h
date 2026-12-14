// Onboard RGB LED patterns
// A FreeRTOS software timer only fires when the LED changes, so a heartbeat
// blip costs about 0.4 wake-ups per second
#pragma once
#include <Arduino.h>

enum Color : uint8_t { OFF = 0, RED = 1, GREEN = 2, BLUE = 4, AMBER = RED | GREEN, PURPLE = RED | BLUE };

struct LedStep {
  uint8_t color;
  uint16_t ms;
};

struct LedPattern {
  const LedStep* steps;
  uint8_t count;
  bool loop;
};

namespace led {
extern const LedPattern kBoot, kWaitingForPhone, kPhoneConnected, kAlertUnacknowledged, kPreAlert,
    kAlert, kCancelled, kRejected, kFault, kTest;

void begin();
// Looping pattern shown when nothing else is playing
void setBackground(const LedPattern& p);
// Plays a pattern now (a one-shot pattern goes back to the background when done)
void play(const LedPattern& p);
}  // namespace led
