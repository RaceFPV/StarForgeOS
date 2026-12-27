#ifndef KALMAN_H
#define KALMAN_H

#include <math.h>
#include <stdint.h>

// One-dimensional Kalman filter for the RSSI stream.
//
// Header-only so the host suite (test/test_native/test_kalman.cpp) exercises
// the same code TimingCore runs: it includes nothing but <math.h>/<stdint.h>.
//
// Naming follows the original implementation: R is the process noise (how much
// the level may drift between samples) and Q the measurement noise (how much
// the ADC reading is trusted). TimingCore scales the config macros down before
// setting them (RSSI_FILTER_R * 0.0001, RSSI_FILTER_Q * 0.01).
class KalmanFilter {
public:
    KalmanFilter()
        : R(1.0f), Q(1.0f), A(1.0f), C(1.0f), B(0.0f), cov(NAN), x(NAN) {}

    // Feed one measurement. Returns the filtered estimate.
    float filter(uint16_t z, uint16_t u = 0) {
        if (isnan(x)) {
            // First measurement - initialize state
            x = (1.0f / C) * z;
            cov = (1.0f / C) * Q * (1.0f / C);
        } else {
            // Compute prediction
            const float predX = (A * x) + (B * u);
            const float predCov = ((A * cov) * A) + R;

            // Calculate Kalman gain
            const float K = predCov * C * (1.0f / ((C * predCov * C) + Q));

            // Apply correction
            x = predX + K * (z - (C * predX));
            cov = predCov - (K * C * predCov);
        }
        return x;
    }

    float lastMeasurement() { return x; }
    void setMeasurementNoise(float noise) { Q = noise; }
    void setProcessNoise(float noise) { R = noise; }

private:
    float R;  // Process noise (noise power desirable)
    float Q;  // Measurement noise (noise power estimated)
    float A;  // State transition matrix
    float C;  // Observation matrix
    float B;  // Control input matrix
    float cov;  // Covariance (initialized to NaN)
    float x;    // Estimated signal without noise (initialized to NaN)
};

#endif  // KALMAN_H
