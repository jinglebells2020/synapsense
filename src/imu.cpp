#include "imu.h"

#include <Wire.h>

namespace {
constexpr uint8_t kAddress = 0x6A;
// Register addresses (LSM6DS3TR-C datasheet, section 9)
constexpr uint8_t FIFO_CTRL1 = 0x06, FIFO_CTRL2 = 0x07, FIFO_CTRL3 = 0x08, FIFO_CTRL4 = 0x09,
                  FIFO_CTRL5 = 0x0A, INT1_CTRL = 0x0D, WHO_AM_I = 0x0F, CTRL1_XL = 0x10,
                  CTRL2_G = 0x11, CTRL3_C = 0x12, CTRL7_G = 0x16, TAP_SRC = 0x1C,
                  FIFO_STATUS1 = 0x3A, FIFO_STATUS3 = 0x3C, FIFO_DATA_OUT_L = 0x3E,
                  TAP_CFG = 0x58, TAP_THS_6D = 0x59, INT_DUR2 = 0x5A, WAKE_UP_THS = 0x5B,
                  MD1_CFG = 0x5E;
constexpr int kWordsPerSample = 6;  // gx gy gz ax ay az, 16 bits each
constexpr int kBytesPerSample = 2 * kWordsPerSample;
constexpr int kSamplesPerRead = 5;  // 60 bytes per I2C read (the Wire buffer is 64)
}  // namespace

// One register write: [register][value]
bool Imu::write(uint8_t reg, uint8_t value) {
  Wire1.beginTransmission(kAddress);
  Wire1.write(reg);
  Wire1.write(value);
  return Wire1.endTransmission() == 0;
}

uint8_t Imu::read(uint8_t reg) {
  uint8_t value = 0;
  readBytes(reg, &value, 1);
  return value;
}

// Burst read starting at reg (repeated START between the address and the read)
bool Imu::readBytes(uint8_t reg, uint8_t* buf, uint8_t len) {
  Wire1.beginTransmission(kAddress);
  Wire1.write(reg);
  if (Wire1.endTransmission(false) != 0) return false;
  if (Wire1.requestFrom(kAddress, len) != len) return false;
  for (uint8_t i = 0; i < len; i++) buf[i] = Wire1.read();
  return true;
}

bool Imu::begin() {
  // The IMU is powered from a GPIO pin (P1.08), so set that pin to high drive strength
  pinMode(PIN_LSM6DS3TR_C_POWER, OUTPUT);
  const uint32_t pin = g_ADigitalPinMap[PIN_LSM6DS3TR_C_POWER];
  NRF_GPIO_Type* port = pin >= 32 ? NRF_P1 : NRF_P0;
  port->PIN_CNF[pin & 0x1F] = (port->PIN_CNF[pin & 0x1F] & ~GPIO_PIN_CNF_DRIVE_Msk) |
                              (GPIO_PIN_CNF_DRIVE_H0H1 << GPIO_PIN_CNF_DRIVE_Pos);
  digitalWrite(PIN_LSM6DS3TR_C_POWER, HIGH);
  delay(20);

  // Internal I2C bus at 400 kHz, then check the chip ID
  Wire1.begin();
  Wire1.setClock(400000);
  if (read(WHO_AM_I) != 0x6A) return false;

  // Software reset
  write(CTRL3_C, 0b00000001);
  delay(10);

  write(CTRL3_C, 0b01000100);
  //               x - No reboot
  //                x - Block data update (no half-old samples)
  //                 xxx - INT active high, push-pull, SPI 4-wire (defaults)
  //                    x - Address auto-increment
  //                     xx - Little endian, no reset

  write(CTRL1_XL, 0b01101100);
  //                xxxx - Accel 416 Hz (fast enough for the tap engine)
  //                    xx - +/-8 g
  //                      xx - Default filter

  write(CTRL2_G, 0b00111100);
  //               xxxx - Gyro 52 Hz
  //                   xx - 2000 dps
  //                     xx - Unused

  write(CTRL7_G, 0b10000000);
  //               x - Gyro normal mode instead of high-performance (less power)
  //                xxxxxxx - Gyro high-pass filter off

  // FIFO: interrupt when 52 samples (1 s) are waiting
  const uint16_t threshold_words = kSamplesPerInterrupt * kWordsPerSample;
  // Bypass mode first, which empties the FIFO
  write(FIFO_CTRL5, 0b00000000);
  // Threshold, low 8 bits then high 3 bits
  write(FIFO_CTRL1, threshold_words & 0xFF);
  write(FIFO_CTRL2, (threshold_words >> 8) & 0x07);

  write(FIFO_CTRL3, 0b00001001);
  //                  xx - Unused
  //                    xxx - Gyro into the FIFO, no decimation
  //                       xxx - Accel into the FIFO, no decimation

  // No third/fourth data set
  write(FIFO_CTRL4, 0b00000000);

  write(FIFO_CTRL5, 0b00011110);
  //                  x - Unused
  //                   xxxx - FIFO rate 52 Hz
  //                       xxx - Continuous mode

  // Double-tap detection
  write(TAP_CFG, 0b10001111);
  //               x - Enable the tap interrupt
  //                xxx - No inactivity, no slope filter
  //                   xxx - Taps on x, y and z
  //                      x - Latch until TAP_SRC is read

  write(TAP_THS_6D, 0b00000101);
  //                  xxx - No 6D/4D
  //                     xxxxx - Tap threshold 5 x (8 g / 32) = 1.25 g

  write(INT_DUR2, 0b01111111);
  //                xxxx - Taps up to 7 x 32 / 416 Hz = 540 ms apart
  //                    xx - Max quiet time
  //                      xx - Max shock time

  write(WAKE_UP_THS, 0b10000000);
  //                   x - Double taps, not just single
  //                    xxxxxxx - No wake-up threshold

  // INT1 interrupt sources
  write(INT1_CTRL, 0b00001000);
  //                 xxxx - Off
  //                     x - INT1 = FIFO threshold...
  //                      xxx - Off

  write(MD1_CFG, 0b00001000);
  //               xxxx - Off
  //                   x - ...or double-tap
  //                    xxx - Off

  pinMode(PIN_LSM6DS3TR_C_INT1, INPUT);
  overrun_ = false;
  return true;
}

// Reads complete samples out of the FIFO, returns how many
int Imu::readFifo(RawSample* out, int max) {
  uint8_t status[2];
  if (!readBytes(FIFO_STATUS1, status, 2)) return 0;
  // Number of unread 16-bit words, and the overrun flag
  uint16_t words = status[0] | ((status[1] & 0x07) << 8);
  if (status[1] & 0x40) overrun_ = true;
  if (words == 0) return 0;

  // Skip to the start of a sample
  // The pattern register says which word comes next (0 = gyro x, 5 = accel z)
  uint8_t pattern[2] = {0, 0};
  if (!readBytes(FIFO_STATUS3, pattern, 2)) return 0;
  uint16_t next_word = pattern[0] | ((pattern[1] & 0x03) << 8);
  while (next_word != 0 && words > 0) {
    uint8_t skipped[2];
    readBytes(FIFO_DATA_OUT_L, skipped, 2);
    words--;
    next_word = (next_word + 1) % kWordsPerSample;
  }

  const int wanted = min(int(words / kWordsPerSample), max);
  uint8_t buf[kSamplesPerRead * kBytesPerSample];
  int done = 0;
  while (done < wanted) {
    const int count = min(kSamplesPerRead, wanted - done);
    // A burst read of FIFO_DATA_OUT wraps from 0x3F back to 0x3E by itself
    if (!readBytes(FIFO_DATA_OUT_L, buf, count * kBytesPerSample)) break;
    // Combine each low/high byte pair into a 16-bit value
    for (int s = 0; s < count; s++) {
      const uint8_t* p = buf + s * kBytesPerSample;
      for (int i = 0; i < 3; i++) {
        out[done + s].g[i] = int16_t(p[2 * i] | (p[2 * i + 1] << 8));
        out[done + s].a[i] = int16_t(p[6 + 2 * i] | (p[7 + 2 * i] << 8));
      }
    }
    done += count;
  }
  return done;
}

// TAP_SRC bit 4 = double tap (reading it clears the latch)
bool Imu::doubleTapped() { return read(TAP_SRC) & 0x10; }

bool Imu::takeOverrun() {
  const bool was = overrun_;
  overrun_ = false;
  return was;
}
