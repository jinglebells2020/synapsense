// LSM6DS3TR-C IMU on the XIAO nRF52840 Sense (internal I2C bus Wire1, address 0x6A)
// The IMU stores accel + gyro samples in its FIFO at 52 Hz and raises INT1 once
// a second (52 samples waiting), so the CPU can sleep in between
// Its tap engine also raises INT1 on a double-tap
#pragma once
#include <Arduino.h>

struct RawSample {
  int16_t g[3];  // Gyro x, y, z (the FIFO stores gyro first, then accel)
  int16_t a[3];  // Accel x, y, z
};

class Imu {
 public:
  static constexpr float kAccelG = 0.000244f;  // g per count at +/-8 g
  static constexpr float kGyroDps = 0.070f;    // dps per count at 2000 dps
  static constexpr int16_t kClip = 32000;      // |count| above this means clipping
  static constexpr uint16_t kSamplesPerInterrupt = 52;

  bool begin();                           // Power up, check the chip ID, set up FIFO + tap
  int readFifo(RawSample* out, int max);  // Reads waiting samples, returns how many
  bool doubleTapped();                    // Double-tap since the last call?
  bool takeOverrun();                     // FIFO overflowed since the last call?
  bool interruptPending() const { return digitalRead(PIN_LSM6DS3TR_C_INT1) == HIGH; }

 private:
  bool write(uint8_t reg, uint8_t value);
  uint8_t read(uint8_t reg);
  bool readBytes(uint8_t reg, uint8_t* buf, uint8_t len);
  bool overrun_ = false;
};
