#include "EffectsRack.h"

#include <cmath>

namespace dmt
{

namespace
{
    inline float readLinear (const std::vector<float>& buf, int size, float readPos) noexcept
    {
        while (readPos < 0.0f) readPos += (float) size;
        while (readPos >= (float) size) readPos -= (float) size;
        const int i0 = (int) readPos;
        const int i1 = (i0 + 1) >= size ? 0 : (i0 + 1);
        const float frac = readPos - (float) i0;
        return buf[(size_t) i0] + frac * (buf[(size_t) i1] - buf[(size_t) i0]);
    }
}

void EffectsRack::prepare (double sampleRate, int maxBlockSize)
{
    juce::ignoreUnused (maxBlockSize);
    sr = juce::jmax (8000.0, sampleRate);

    auto hpfCoeffs = juce::dsp::IIR::Coefficients<float>::makeHighPass (sr, 88.0f, 0.707f);
    auto presCoeffs = juce::dsp::IIR::Coefficients<float>::makePeakFilter (sr, 3200.0f, 0.85f,
                                                                           juce::Decibels::decibelsToGain (2.2f));
    for (int ch = 0; ch < 2; ++ch)
    {
        hpf[ch].coefficients = hpfCoeffs;
        presence[ch].coefficients = presCoeffs;
        hpf[ch].reset();
        presence[ch].reset();
    }

    chorusSize = juce::jmax (512, (int) std::ceil (sr * 0.05));
    chorusBufL.assign ((size_t) chorusSize, 0.0f);
    chorusBufR.assign ((size_t) chorusSize, 0.0f);

    smoothWidth.reset (sr, 0.02);
    reset();
}

void EffectsRack::reset()
{
    for (int ch = 0; ch < 2; ++ch)
    {
        hpf[ch].reset();
        presence[ch].reset();
    }

    std::fill (chorusBufL.begin(), chorusBufL.end(), 0.0f);
    std::fill (chorusBufR.begin(), chorusBufR.end(), 0.0f);

    chorusWrite = 0;
    chorusPhase = 0.0;
}

void EffectsRack::process (juce::AudioBuffer<float>& stereoBuffer, const FxParams& params)
{
    const int numSamples = stereoBuffer.getNumSamples();
    if (numSamples <= 0 || stereoBuffer.getNumChannels() < 2 || chorusSize <= 1)
        return;

    auto* left = stereoBuffer.getWritePointer (0);
    auto* right = stereoBuffer.getWritePointer (1);

    smoothWidth.setTargetValue (juce::jlimit (0.0f, 1.0f, params.stereoWidth));

    const float drive = 1.0f + juce::jlimit (0.0f, 1.0f, params.warmthDrive) * 1.4f;
    const float driveNorm = 1.0f / std::tanh (drive);

    const double chorusInc = juce::MathConstants<double>::twoPi * 0.65 / sr;
    const float baseChorusMsL = 0.0085f * (float) sr;
    const float baseChorusMsR = 0.0135f * (float) sr;
    const float chorusDepth = 0.0028f * (float) sr;

    for (int i = 0; i < numSamples; ++i)
    {
        float inL = hpf[0].processSample (left[i]);
        float inR = hpf[1].processSample (right[i]);

        inL = presence[0].processSample (inL);
        inR = presence[1].processSample (inR);

        if (params.warmthDrive > 0.01f)
        {
            inL = std::tanh (inL * drive) * driveNorm;
            inR = std::tanh (inR * drive) * driveNorm;
        }

        const float w = smoothWidth.getNextValue();
        chorusBufL[(size_t) chorusWrite] = inL;
        chorusBufR[(size_t) chorusWrite] = inR;

        float sigL = inL;
        float sigR = inR;

        if (w > 0.002f)
        {
            const float lfo = (float) std::sin (chorusPhase);
            const float dL = baseChorusMsL + chorusDepth * lfo;
            const float dR = baseChorusMsR - chorusDepth * lfo;
            const float wetL = readLinear (chorusBufL, chorusSize, (float) chorusWrite - dL);
            const float wetR = readLinear (chorusBufR, chorusSize, (float) chorusWrite - dR);

            sigL = inL * (1.0f - 0.35f * w) + wetL * (0.55f * w);
            sigR = inR * (1.0f - 0.35f * w) + wetR * (0.55f * w);
        }

        chorusPhase += chorusInc;
        if (chorusPhase >= juce::MathConstants<double>::twoPi)
            chorusPhase -= juce::MathConstants<double>::twoPi;
        if (++chorusWrite >= chorusSize)
            chorusWrite = 0;

        left[i] = sigL;
        right[i] = sigR;
    }
}

} // namespace dmt
