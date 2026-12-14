// Turns the 52 Hz IMU stream into movement features, once per second
// Every second it looks back over the last 4 s and measures, separately for
// the accelerometer and the gyroscope, how strong the motion is (RMS), its
// main frequency and how rhythmic it is (FFT)
// Plain C++, so the same code also runs on a computer for tests and replays
#pragma once
#include <stdint.h>

#include "fft.h"

struct Sample {
  float ax, ay, az;  // Acceleration, g
  float gx, gy, gz;  // Rotation speed, dps
};

struct Features {
  float acc_rms = 0;     // Acceleration without gravity, RMS over 4 s, g
  float gyr_rms = 0;     // Rotation speed, RMS over 4 s, dps
  float acc_rms_1s = 0;  // Same over the newest 1 s (is it moving now?)
  float gyr_rms_1s = 0;
  float acc_dom_hz = 0;  // Dominant frequency, Hz
  float gyr_dom_hz = 0;
  float acc_rhythm = 0;  // How much of the motion is that one rhythm, 0 to 1
  float gyr_rhythm = 0;
};

class FeatureExtractor {
 public:
  static constexpr int kFs = 52;        // Samples per second
  static constexpr int kWin = 4 * kFs;  // Window: the last 4 s (208 samples)
  static constexpr int kHop = kFs;      // New features every 1 s

  FeatureExtractor();
  // Adds one sample, returns true when new features are ready
  bool push(const Sample& s);
  const Features& features() const { return features_; }
  void reset();

 private:
  void compute();
  void addPowerSpectrum(const float* signal, float* power);
  static void findRhythm(const float* power, float* dom_hz, float* rhythm);

  // Last kWin samples of each axis (3 accel + 3 gyro) after the high-pass filter
  // Ring buffer, the oldest sample gets overwritten
  float axes_[6][kWin];
  int next_ = 0;            // Slot for the next sample
  int stored_ = 0;          // Samples in the window, up to kWin
  int since_features_ = 0;  // Samples since features were last computed

  // High-pass filter (0.5 Hz): removes gravity and gyro drift
  float prev_in_[6] = {0};
  float prev_out_[6] = {0};
  bool filter_started_ = false;

  float hann_[kWin];  // Hann window, fades the edges in and out before the FFT
  Fft fft_;
  Features features_;
};
