// BLE link to a phone (nRF Connect or any BLE app)
// Service 7a3e0001-5c1f-4d2b-9a61-53594e415053 ("SynapSense"), all values are text
//   ...0002 Alert    read/notify  pre-alert, alert, updates, ended, cancelled
//   ...0003 Status   read/notify  state, battery, activity, faults
//   ...0004 Live     notify       features every second (for tuning)
//   ...0005 Command  write        cancel, ack, test, status
// Plus the standard Battery Service and Device Information
#pragma once
#include <Arduino.h>

#include "commands.h"

namespace ble {
// wake() is called from the BLE task when a command arrives or a phone connects
// or disconnects, so the main loop doesn't wait for the next IMU interrupt
void begin(void (*wake)());
bool connected();
void sendAlert(const char* text);  // Stays readable, resent if the phone missed it
void sendStatus(const char* text);
void sendLive(const char* text);   // Only if a phone subscribed
void setBattery(uint8_t percent);
Command takeCommand();             // Latest phone command, or Command::None
void advertiseFast();              // Reconnect faster after an alert
}  // namespace ble
