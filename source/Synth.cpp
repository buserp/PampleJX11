/*
  ==============================================================================

    Synth.cpp
    Created: 8 Feb 2026 5:02:20pm
    Author:  Paul Buser

  ==============================================================================
*/

#include "Synth.h"

Synth::Synth() {
    sampleRate = 44100.0f;
}

void Synth::allocateResources(double sampleRate_, int /*samplesPerBlock*/) {
    sampleRate = static_cast<float>(sampleRate_);
}

void Synth::deallocateResources() {
    // Do nothing yet
}

void Synth::reset() {
    for (Voice& v : voices) {
        v.reset();
    }
    noiseGen.reset();
    pitchBend = 1.0f;
    sustainPedalPressed = false;
    outputLevelSmoother.reset(sampleRate, 0.05);
    lfo = 0.0f;
    lfoStep = 0;
    modWheel = 0.0f;
}

void Synth::render(float** outputBuffers, int sampleCount) {
    float* outputBufferLeft = outputBuffers[0];
    float* outputBufferRight = outputBuffers[1];

    for (Voice& voice : voices) {
        voice.osc1.period = voice.period * pitchBend;
        voice.osc2.period = voice.osc1.period * detune;
    }

    for (int sample = 0; sample < sampleCount; ++sample) {
        float noise = noiseGen.nextValue() * noiseMix;
        updateLFO();

        float outputLeft = 0.0f;
        float outputRight = 0.0f;

        for (Voice& voice : voices) {
            if (voice.env.isActive()) {
                float output = voice.render(noise);
                outputLeft += output * voice.panLeft;
                outputRight += output * voice.panRight;
            }
        }

        float outputLevel = outputLevelSmoother.getNextValue();
        outputLeft *= outputLevel;
        outputRight *= outputLevel;

        if (outputBufferRight != nullptr) {
            outputBufferLeft[sample] = outputLeft;
            outputBufferRight[sample] = outputRight;
        } else {
            outputBufferLeft[sample] = (outputLeft + outputRight) * 0.5f;
        }
    }

    for (Voice& voice : voices) {
        if (!voice.env.isActive()) {
            voice.env.reset();
        }
    }

    protectYourEars(outputBufferLeft, sampleCount);
    protectYourEars(outputBufferRight, sampleCount);
}

void Synth::controlChange(uint8_t data1, uint8_t data2) {
    switch (data1) {
        // Sustain pedal
        case 0x40: {
            sustainPedalPressed = (data2 >= 64);
            if (!sustainPedalPressed) {
                noteOff(SUSTAIN);
            }
            break;
        }
        // All notes off
        default: {
            if (data1 >= 0x78) {
                for (Voice& voice : voices) {
                    voice.reset();
                }
                sustainPedalPressed = false;
            }
            break;
        }
    }
}

void Synth::midiMessage(uint8_t data0, uint8_t data1, uint8_t data2) {
    // uint8_t channel = data0 & 0x0F;
    switch (data0 & 0xF0) {
        // Note off
        case 0x80: {
            noteOff(data1 & 0x7F);
            break;
        }
        // Note on
        case 0x90: {
            uint8_t note = data1 & 0x7F;
            uint8_t velo = data2 & 0x7F;
            if (velo > 0) {
                noteOn(note, velo);
            } else {
                noteOff(note);
            }
            break;
        }
        // Pitch bend
        case 0xE0: {
            pitchBend = std::exp(-0.000014102f * float(data1 + 128 * data2 - 8192));
            break;
        }
        // Control change (CC)
        case 0XB0: {
            controlChange(data1, data2);
            break;
        }
        // Modwheel
        case 0X01: {
            modWheel = 0.000005f * float(data2 * data2);
            break;
        }
    }
}

void Synth::noteOn(int note, int velocity) {
    if (ignoreVelocity) {
        velocity = 80;
    }
    int voiceIndex = 0;
    if (numVoices == 1) // monophonic
    {
        if (voices[0].note > NOTE_OFF) // legato
        {
            shiftQueuedNotes();
            restartMonoVoice(note, velocity);
            return;
        }
    } else {
        voiceIndex = findFreeVoice();
    }
    startVoice(voiceIndex, note, velocity);
}

void Synth::startVoice(int v, int note, int velocity) {
    float period = calcPeriod(v, note);
    Voice& voice = voices[size_t(v)];

    voice.note = note;
    voice.updatePanning();

    voice.period = period;

    // Official velocity curve of the MIDI Association(tm)
    // x^2 / 127
    float velocityCurved = static_cast<float>(velocity * velocity) * VELOCITY_CURVE_CONSTANT;
    voice.osc1.amplitude = volumeTrim * velocityCurved;
    voice.osc2.amplitude = voice.osc1.amplitude * oscMix;

    if (vibrato == 0.0f && pwmDepth > 0.0f) {
        voice.osc2.squareWave(voice.osc1, voice.period);
    }

    voice.osc2.reset();
    voice.osc1.reset();

    Envelope& env = voice.env;

    env.attackMultiplier = envAttack;
    env.decayMultiplier = envDecay;
    env.sustainLevel = envSustain;
    env.releaseMultiplier = envRelease;
    env.attack();
}

void Synth::noteOff(int note) {
    if ((numVoices == 1) && voices[0].note == note) {
        int queuedNote = nextQueuedNote();
        if (queuedNote > NOTE_OFF) {
            restartMonoVoice(queuedNote, -1);
        }
    }
    for (Voice& voice : voices) {
        if (voice.note == note) {
            if (sustainPedalPressed) {
                voice.note = SUSTAIN;
            } else {
                voice.release();
                voice.note = NOTE_OFF;
            }
        }
    }
}

float Synth::calcPeriod(int v, int note) const {
    float period = tune * std::exp2(-EQUAL_TEMPERAMENT_RATIO * (float(note) + ANALOG_DRIFT * float(v)));
    while (period < MIN_PERIOD_IN_SAMPLES || period * detune < MIN_PERIOD_IN_SAMPLES) {
        period += period;
    }
    return period;
}

int Synth::findFreeVoice() const {
    int v = 0;
    float l = 100.0f; // initially louder than any envelope
    for (int i = 0; i < MAX_VOICES; i++) {
        const auto& voice = voices[size_t(i)];
        if (voice.env.level < l && !voice.env.isInAttack()) {
            l = voice.env.level;
            v = i;
        }
    }
    return v;
}

void Synth::restartMonoVoice(int note, int /*velocity*/) {
    float period = calcPeriod(0, note);

    Voice& voice = voices[0];
    voice.period = period;

    voice.env.level += SILENCE + SILENCE;
    voice.note = note;
    voice.updatePanning();
}

void Synth::shiftQueuedNotes() {
    for (int tmp = MAX_VOICES - 1; tmp > 0; tmp--) {
        voices[size_t(tmp)].note = voices[size_t(tmp - 1)].note;
        voices[size_t(tmp)].release();
    }
}

int Synth::nextQueuedNote() {
    int held = 0;
    for (int v = MAX_VOICES - 1; v > 0; v--) {
        if (voices[size_t(v)].note > NOTE_OFF) {
            held = v;
        }
    }
    if (held > 0) {
        int note = voices[size_t(held)].note;
        voices[size_t(held)].note = 0;
        return note;
    }
    return 0;
}

void Synth::updateLFO() {
    lfoStep -= 1;
    if (lfoStep <= 0) {
        lfoStep = LFO_MAX;

        lfo += lfoInc;
        if (lfo > PI) {
            lfo -= TWO_PI;
        }

        const float sine = std::sin(lfo);

        float vibratoMod = 1.0f + sine * (modWheel * vibrato);
        float pwm = 1.0f + sine * (modWheel * pwmDepth);

        for (Voice &voice : voices) {
            if (voice.env.isActive()) {
                voice.osc1.modulation = vibratoMod;
                voice.osc2.modulation = pwm;
            }
        }
    }
}