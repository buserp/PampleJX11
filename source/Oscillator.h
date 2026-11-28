/*
  ==============================================================================

    Oscillator.h
    Created: 8 Feb 2026 5:48:59pm
    Author:  Paul Buser

  ==============================================================================
*/

#pragma once

#include <cmath>
#include <numbers>

constexpr float PI = std::numbers::pi_v<float>;
constexpr float TWO_PI = PI * 2;
constexpr float PI_OVER_4 = PI / 4;

class Oscillator {
public:
    float period;
    float amplitude = 1.0f;
    float modulation = 1.0f;

    void reset() {
        inc = 0.0f;
        phase = 0.0f;
        dc = 0.0f;
    }

    // BLIT
    float nextSample() {
        float output = 0.0f;

        phase += inc;

        if (phase <= PI_OVER_4) {
            float halfPeriod = (period / 2.0f) * modulation;
            phaseMax = std::floor(0.5f + halfPeriod) - 0.5f;
            dc = 0.5f * amplitude / phaseMax;
            phaseMax *= PI;

            inc = phaseMax / halfPeriod;
            phase = -phase;

            sin0 = amplitude * std::sin(phase);
            sin1 = amplitude * std::sin(phase - inc);
            dsin = 2.0f * std::cos(inc);

            if (phase * phase > 1e-9) {
                output = sin0 / phase;
            } else {
                output = amplitude;
            }
        } else {
            if (phase > phaseMax) {
                phase = phaseMax + phaseMax - phase;
                inc = -inc;
            }

            float sinp = dsin * sin0 - sin1;
            sin1 = sin0;
            sin0 = sinp;

            output = sinp / phase;
        }
        return output - dc;
    }

    void squareWave(Oscillator& other, float newPeriod) {
        reset();

        if (other.inc > 0.0f) {
            phase = other.phaseMax + other.phaseMax - other.phase;
            inc = -other.inc;
        } else if (other.inc < 0.0f) {
            phase = other.phase;
            inc = other.inc;
        } else {
            phase = -PI;
            inc = PI;
        }

        phase += PI * newPeriod / 2.0f;
        phaseMax = phase;
    }

private:
    float phase;
    float phaseMax;
    float inc;

    float sin0;
    float sin1;
    float dsin;

    float dc;
};
