/* Copyright 2013-2019 Matt Tytel
 *
 * vital is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * vital is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with vital.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "synth_oscillator_test.h"
#include "Osc2Analog.h"
#include "synth_oscillator.h"
#include "wavetable.h"
#include "wavetable_creator.h"

void SynthOscillatorTest::runTest() {
  beginTest("Analog wave morph source");
  vital::Wavetable analog_wavetable(vital::kNumOscillatorWaveFrames);
  WavetableCreator creator(&analog_wavetable);
  creator.init();

  expectEquals(analog_wavetable.numFrames(), vital::kNumOscillatorWaveFrames);
  expectEquals(analog_wavetable.getName(), std::string("Analog"));

  float expected[vital::WaveFrame::kWaveformSize];
  Osc2Analog::renderWaveform(expected, vital::WaveFrame::kWaveformSize,
                             Osc2Analog::kSine, 440.0f);
  const float* sine_frame = analog_wavetable.getBuffer(0);
  float scale = sine_frame[1] / expected[1];
  float max_error = 0.0f;
  for (int i = 0; i < vital::WaveFrame::kWaveformSize; ++i)
    max_error = std::max(max_error, std::abs(sine_frame[i] - expected[i] * scale));
  expect(max_error < 0.001f);

  float expected_triangle[vital::WaveFrame::kWaveformSize];
  Osc2Analog::renderWaveform(expected_triangle, vital::WaveFrame::kWaveformSize,
                             Osc2Analog::kTriangle, 440.0f);
  const float* middle_frame = analog_wavetable.getBuffer(vital::kNumOscillatorWaveFrames / 8);
  float max_morph_error = 0.0f;
  for (int i = 0; i < vital::WaveFrame::kWaveformSize; ++i) {
    float expected_morph = 0.5f * (expected[i] + expected_triangle[i]) * scale;
    max_morph_error = std::max(max_morph_error, std::abs(middle_frame[i] - expected_morph));
  }
  expect(max_morph_error < 0.001f);

  vital::Wavetable wavetable(vital::kNumOscillatorWaveFrames);

  std::unique_ptr<vital::SynthOscillator> osc = std::make_unique<vital::SynthOscillator>(&wavetable);
  // runInputBoundsTest(osc.get());
}

static SynthOscillatorTest synth_oscillator_test;
