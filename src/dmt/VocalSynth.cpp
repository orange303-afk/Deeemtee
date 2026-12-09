#include "VocalSynth.h"
#include "AudioTools.h"
#include "PitchTracker.h"

#include <world/cheaptrick.h>
#include <world/d4c.h>
#include <world/dio.h>
#include <world/harvest.h>
#include <world/stonemask.h>
#include <world/synthesis.h>

#if defined (_MSC_VER)
 #pragma warning (push)
 #pragma warning (disable : 4244 4267 4458 4100 4305)
#endif
#include "signalsmith-stretch.h"
#if defined (_MSC_VER)
 #pragma warning (pop)
#endif

#include <algorithm>
#include <cmath>
#include <numeric>

namespace dmt
{

namespace
{
    // WORLD's matlabfunctions.cpp keeps internal RNG state; serialize WORLD calls.
    juce::CriticalSection& getWorldLock()
    {
        static juce::CriticalSection lock;
        return lock;
    }

    double computeMedianF0 (const std::vector<double>& f0)
    {
        std::vector<double> voiced;
        voiced.reserve (f0.size());
        for (double v : f0)
            if (v > 40.0)
                voiced.push_back (v);

        if (voiced.empty())
            return 0.0;

        std::sort (voiced.begin(), voiced.end());
        return voiced[voiced.size() / 2];
    }

    /** Builds a monotonic mapping outFrame (0..outFrames-1) -> srcFrame (startF..endF-1)
        that stretches/compresses steady vowels first while keeping consonants crisp. */
    std::vector<double> buildVowelAwareTimeMap (const std::vector<float>& weights,
                                                int startF, int endF,
                                                int outFrames)
    {
        const int srcFrames = juce::jmax (1, endF - startF);
        outFrames = juce::jmax (2, outFrames);

        std::vector<double> map ((size_t) outFrames, (double) startF);
        if (srcFrames <= 1)
            return map;

        const double targetSpan = (double) (outFrames - 1);
        const double srcSpan = (double) (srcFrames - 1);

        // If lengths match closely, keep linear 1:1 map.
        if (std::abs (targetSpan - srcSpan) < 1.5)
        {
            for (int k = 0; k < outFrames; ++k)
                map[(size_t) k] = (double) startF + (double) k * srcSpan / targetSpan;
            return map;
        }

        // Compute per-step duration `dt[i]` for each transition i -> i+1.
        const int steps = srcFrames - 1;
        std::vector<double> w ((size_t) steps, 0.15);
        double wSum = 0.0;

        for (int i = 0; i < steps; ++i)
        {
            const int idx = juce::jlimit (0, (int) weights.size() - 1, startF + i);
            const double val = juce::jlimit (0.05, 1.0, (double) weights[(size_t) idx]);
            w[(size_t) i] = val;
            wSum += val;
        }

        std::vector<double> dt ((size_t) steps, 1.0);

        if (targetSpan > srcSpan)
        {
            // Stretching: allocate extra duration mainly to steady vowels.
            const double extra = targetSpan - srcSpan;
            if (wSum > 1.0e-6)
            {
                for (int i = 0; i < steps; ++i)
                    dt[(size_t) i] = 1.0 + extra * (w[(size_t) i] / wSum);
            }
            else
            {
                const double scale = targetSpan / srcSpan;
                for (int i = 0; i < steps; ++i)
                    dt[(size_t) i] = scale;
            }
        }
        else
        {
            // Compressing: squeeze steady vowels first, keep consonants intelligible.
            double deficit = srcSpan - targetSpan;
            // First pass: shrink proportional to vowel weight down to min 0.35.
            double reducible = 0.0;
            for (int i = 0; i < steps; ++i)
                reducible += 0.65 * w[(size_t) i];

            if (reducible > 1.0e-6)
            {
                const double frac = juce::jmin (1.0, deficit / reducible);
                for (int i = 0; i < steps; ++i)
                    dt[(size_t) i] = 1.0 - frac * 0.65 * w[(size_t) i];
            }

            // Second pass: normalize exact total to targetSpan.
            double curSum = 0.0;
            for (double v : dt) curSum += v;
            const double norm = curSum > 1.0e-6 ? targetSpan / curSum : 1.0;
            for (double& v : dt) v = juce::jmax (0.05, v * norm);
        }

        // Integrate cumulative output positions for each source frame.
        std::vector<double> cum ((size_t) srcFrames, 0.0);
        for (int i = 0; i < steps; ++i)
            cum[(size_t) (i + 1)] = cum[(size_t) i] + dt[(size_t) i];

        const double totalCum = cum.back();
        if (totalCum <= 1.0e-6)
        {
            for (int k = 0; k < outFrames; ++k)
                map[(size_t) k] = (double) startF + (double) k * srcSpan / targetSpan;
            return map;
        }

        // Invert cum[] cleanly via binary search.
        for (int k = 0; k < outFrames; ++k)
        {
            const double pos = (double) k * totalCum / targetSpan;
            auto it = std::upper_bound (cum.begin(), cum.end(), pos);
            int idx = (int) std::distance (cum.begin(), it) - 1;
            idx = juce::jlimit (0, steps - 1, idx);

            const double c0 = cum[(size_t) idx];
            const double c1 = cum[(size_t) (idx + 1)];
            const double frac = (c1 > c0 + 1.0e-9) ? juce::jlimit (0.0, 1.0, (pos - c0) / (c1 - c0)) : 0.0;
            map[(size_t) k] = (double) (startF + idx) + frac;
        }

        return map;
    }

    void synthesizeWorldInternal (const AnalyzedSpeech& speech,
                                  const SynthParams& params,
                                  juce::AudioBuffer<float>& outMono)
    {
        const int sr = (int) std::lround (speech.sampleRate);
        const int totalFrames = speech.f0Length;
        const int numBins = speech.numBins;
        const double framePeriodMs = speech.framePeriodMs;

        const int startF = juce::jlimit (0, juce::jmax (0, totalFrames - 2),
                                         (int) std::floor (params.sliceStart * (double) totalFrames));
        const int endF = juce::jlimit (startF + 2, totalFrames,
                                       (int) std::ceil (params.sliceEnd * (double) totalFrames));
        const int sliceFrames = endF - startF;

        int outFrames = sliceFrames;
        if (params.speechMode == SpeechMode::fit && params.targetDurationSeconds > 0.02)
            outFrames = juce::jmax (4, (int) std::lround (params.targetDurationSeconds * 1000.0 / framePeriodMs) + 1);
        else if (params.speechMode == SpeechMode::chop && params.targetDurationSeconds > 0.02)
            outFrames = juce::jlimit (4, sliceFrames,
                                      (int) std::lround (params.targetDurationSeconds * 1000.0 / framePeriodMs) + 1);

        std::vector<double> frameMap;
        if (params.speechMode == SpeechMode::chop)
        {
            frameMap.resize ((size_t) outFrames);
            for (int k = 0; k < outFrames; ++k)
                frameMap[(size_t) k] = juce::jmin ((double) (endF - 1), (double) (startF + k));
        }
        else
        {
            frameMap = buildVowelAwareTimeMap (speech.stretchWeight, startF, endF, outFrames);
        }

        const double targetHz = midiNoteToHz (params.midiNote);
        const double baseF0 = speech.medianF0 > 40.0 ? speech.medianF0 : 130.81;
        const double transposeRatio = std::pow (2.0, noteToSemitones (params.midiNote) / 12.0);
        const double naturalRatio = params.forcePitch ? (targetHz / baseF0) : transposeRatio;

        // Formant shift: user shift + optional pitch-linked varispeed character.
        const double pitchShiftSemis = 12.0 * std::log2 (juce::jmax (0.05, naturalRatio));
        const double totalFormantSemis = juce::jlimit (-18.0, 18.0,
            params.formantShiftSemitones + params.formantLink * pitchShiftSemis);
        // Shifting formants UP by +S semitones means reading spectral envelope from lower bins.
        const double formantScale = std::pow (2.0, -totalFormantSemis / 12.0);

        const double glideFromHz = params.glideFromMidiNote >= 0 ? midiNoteToHz (params.glideFromMidiNote) : -1.0;
        const double robot = juce::jlimit (0.0, 1.0, params.robotize);

        std::vector<double> outF0 ((size_t) outFrames, 0.0);
        std::vector<double> outSpFlat ((size_t) outFrames * (size_t) numBins, 1.0e-12);
        std::vector<double> outApFlat ((size_t) outFrames * (size_t) numBins, 1.0);
        std::vector<double*> spPtrs ((size_t) outFrames, nullptr);
        std::vector<double*> apPtrs ((size_t) outFrames, nullptr);

        for (int k = 0; k < outFrames; ++k)
        {
            spPtrs[(size_t) k] = outSpFlat.data() + (size_t) k * (size_t) numBins;
            apPtrs[(size_t) k] = outApFlat.data() + (size_t) k * (size_t) numBins;
        }

        const double twoPi = juce::MathConstants<double>::twoPi;

        for (int k = 0; k < outFrames; ++k)
        {
            const double pos = juce::jlimit (0.0, (double) (totalFrames - 1), frameMap[(size_t) k]);
            const int f0Idx = juce::jlimit (0, totalFrames - 1, (int) std::floor (pos));
            const int f1Idx = juce::jmin (totalFrames - 1, f0Idx + 1);
            const double frac = pos - (double) f0Idx;

            const double srcF0a = speech.f0[(size_t) f0Idx];
            const double srcF0b = speech.f0[(size_t) f1Idx];
            const bool voiced = (srcF0a > 40.0 || srcF0b > 40.0);

            const double tSec = (double) k * framePeriodMs * 0.001;

            if (voiced)
            {
                double basePitch = targetHz;
                if (! params.forcePitch)
                {
                    const double interpSrc = (srcF0a > 40.0 && srcF0b > 40.0)
                                                 ? srcF0a * (1.0 - frac) + srcF0b * frac
                                                 : (srcF0a > 40.0 ? srcF0a : srcF0b);
                    basePitch = interpSrc * naturalRatio;
                }

                // Legato / syllable pitch glide.
                if (glideFromHz > 30.0 && params.glideSeconds > 0.005 && tSec < params.glideSeconds)
                {
                    const double u = tSec / params.glideSeconds;
                    const double smooth = u * u * (3.0 - 2.0 * u);
                    const double logStart = std::log2 (glideFromHz);
                    const double logEnd = std::log2 (basePitch);
                    basePitch = std::pow (2.0, logStart + smooth * (logEnd - logStart));
                }

                // Delayed vibrato so attacks stay crisp and sustained notes bloom.
                if (params.vibratoDepthCents > 0.1 && tSec > 0.14)
                {
                    const double vibRamp = juce::jlimit (0.0, 1.0, (tSec - 0.14) / 0.25);
                    const double cents = params.vibratoDepthCents * vibRamp
                                       * std::sin (twoPi * params.vibratoRateHz * (tSec - 0.14));
                    basePitch *= std::pow (2.0, cents / 1200.0);
                }

                outF0[(size_t) k] = juce::jlimit (45.0, 1800.0, basePitch);
            }
            else
            {
                outF0[(size_t) k] = 0.0;
            }

            const double* spA = speech.spectrogramFlat.data() + (size_t) f0Idx * (size_t) numBins;
            const double* spB = speech.spectrogramFlat.data() + (size_t) f1Idx * (size_t) numBins;
            const double* apA = speech.aperiodicityFlat.data() + (size_t) f0Idx * (size_t) numBins;
            const double* apB = speech.aperiodicityFlat.data() + (size_t) f1Idx * (size_t) numBins;

            double* dstSp = spPtrs[(size_t) k];
            double* dstAp = apPtrs[(size_t) k];

            for (int b = 0; b < numBins; ++b)
            {
                // Apply formant warp on voiced frames; keep unvoiced consonant spectrum intact
                // (or only mildly shifted) so sibilants stay crisp and natural.
                const double scale = voiced ? formantScale : (1.0 + 0.25 * (formantScale - 1.0));
                const double srcBin = (double) b * scale;

                double spVal = 1.0e-12;
                double apVal = 1.0;

                if (srcBin >= (double) (numBins - 1))
                {
                    // Gentle high-frequency rolloff past Nyquist avoids harsh metallic edge.
                    const double overshoot = (srcBin - (double) (numBins - 1)) / juce::jmax (1.0, (double) numBins * 0.15);
                    const double atten = std::exp (-overshoot * 3.0);
                    const double sA = juce::jmax (1.0e-12, spA[numBins - 1]);
                    const double sB = juce::jmax (1.0e-12, spB[numBins - 1]);
                    spVal = std::exp (std::log (sA) * (1.0 - frac) + std::log (sB) * frac) * atten;
                    apVal = apA[numBins - 1] * (1.0 - frac) + apB[numBins - 1] * frac;
                }
                else
                {
                    const int b0 = juce::jlimit (0, numBins - 1, (int) std::floor (srcBin));
                    const int b1 = juce::jmin (numBins - 1, b0 + 1);
                    const double bf = srcBin - (double) b0;

                    const double s00 = std::log (juce::jmax (1.0e-12, spA[b0]));
                    const double s01 = std::log (juce::jmax (1.0e-12, spA[b1]));
                    const double s10 = std::log (juce::jmax (1.0e-12, spB[b0]));
                    const double s11 = std::log (juce::jmax (1.0e-12, spB[b1]));

                    const double logSpA = s00 * (1.0 - bf) + s01 * bf;
                    const double logSpB = s10 * (1.0 - bf) + s11 * bf;
                    spVal = std::exp (logSpA * (1.0 - frac) + logSpB * frac);

                    const double a0 = apA[b0] * (1.0 - bf) + apA[b1] * bf;
                    const double a1 = apB[b0] * (1.0 - bf) + apB[b1] * bf;
                    apVal = a0 * (1.0 - frac) + a1 * frac;
                }

                // Robotize tightens voiced excitation while leaving consonants noisy.
                if (voiced && robot > 0.001)
                {
                    // Protect very high frequencies (> 5 kHz) slightly so breath stays natural.
                    const double freqHz = (double) b * speech.sampleRate / (double) speech.fftSize;
                    const double hfKeep = freqHz > 5000.0 ? 0.45 : 1.0;
                    apVal *= (1.0 - 0.85 * robot * hfKeep);
                }

                dstSp[b] = juce::jmax (1.0e-12, spVal);
                dstAp[b] = juce::jlimit (0.0005, 1.0, apVal);
            }
        }

        const int yLength = (int) ((double) (outFrames - 1) * framePeriodMs * 0.001 * (double) sr) + 1;
        std::vector<double> y ((size_t) yLength, 0.0);

        {
            const juce::ScopedLock worldGuard (getWorldLock());
            Synthesis (outF0.data(), outFrames, spPtrs.data(), apPtrs.data(),
                       speech.fftSize, framePeriodMs, sr, yLength, y.data());
        }

        int finalSamples = yLength;
        if ((params.speechMode == SpeechMode::fit || params.speechMode == SpeechMode::chop)
            && params.targetDurationSeconds > 0.02)
        {
            finalSamples = juce::jmax (32, (int) std::llround (params.targetDurationSeconds * speech.sampleRate));
        }

        outMono.setSize (1, finalSamples, false, true, true);
        outMono.clear();
        auto* dst = outMono.getWritePointer (0);
        const int copyCount = juce::jmin (finalSamples, yLength);
        for (int i = 0; i < copyCount; ++i)
        {
            const double v = y[(size_t) i];
            dst[i] = std::isfinite (v) ? (float) v : 0.0f;
        }
    }

    void synthesizePolyStretchInternal (const AnalyzedSpeech& speech,
                                        const SynthParams& params,
                                        juce::AudioBuffer<float>& outMono)
    {
        const int totalIn = speech.rawMono.getNumSamples();
        if (totalIn < 16)
        {
            outMono.setSize (1, 16, false, true, true);
            outMono.clear();
            return;
        }

        const int s0 = juce::jlimit (0, totalIn - 2, (int) std::floor (params.sliceStart * (double) totalIn));
        const int s1 = juce::jlimit (s0 + 2, totalIn, (int) std::ceil (params.sliceEnd * (double) totalIn));
        const int inLen = s1 - s0;

        int outLen = inLen;
        if (params.speechMode == SpeechMode::fit && params.targetDurationSeconds > 0.02)
            outLen = juce::jmax (64, (int) std::llround (params.targetDurationSeconds * speech.sampleRate));
        else if (params.speechMode == SpeechMode::chop && params.targetDurationSeconds > 0.02)
            outLen = juce::jlimit (64, inLen, (int) std::llround (params.targetDurationSeconds * speech.sampleRate));

        const int effectiveInLen = (params.speechMode == SpeechMode::chop) ? juce::jmin (inLen, outLen) : inLen;

        double transposeSemis = noteToSemitones (params.midiNote);
        if (params.forcePitch && speech.medianF0 > 40.0)
        {
            const double targetHz = midiNoteToHz (params.midiNote);
            transposeSemis = juce::jlimit (-24.0, 24.0, 12.0 * std::log2 (targetHz / speech.medianF0));
        }

        const double totalFormantSemis = juce::jlimit (-18.0, 18.0,
            params.formantShiftSemitones + params.formantLink * transposeSemis);

        signalsmith::stretch::SignalsmithStretch<float> stretch (0xD3337E);
        stretch.presetDefault (1, (float) speech.sampleRate);
        stretch.setTransposeSemitones ((float) transposeSemis);
        stretch.setFormantSemitones ((float) totalFormantSemis, /*compensatePitch=*/ true);

        const int inLat = stretch.inputLatency();
        const int outLat = stretch.outputLatency();
        const double playbackRate = (double) effectiveInLen / (double) juce::jmax (1, outLen);

        // Zero-latency offline layout: [audio(effectiveInLen), zeros(inLat)]
        std::vector<float> paddedIn ((size_t) (effectiveInLen + inLat), 0.0f);
        std::copy (speech.rawMono.getReadPointer (0) + s0,
                   speech.rawMono.getReadPointer (0) + s0 + effectiveInLen,
                   paddedIn.begin());

        const float* seekPtrs[1] = { paddedIn.data() };
        stretch.seek (seekPtrs, juce::jmin (inLat, (int) paddedIn.size()), playbackRate);

        std::vector<float> rawOut ((size_t) (outLen + outLat), 0.0f);

        // Process main body in chunks for smooth spectral tracking.
        constexpr int chunkOut = 2048;
        int outDone = 0;
        int inCursor = juce::jmin (inLat, (int) paddedIn.size());

        while (outDone < outLen)
        {
            const int thisOut = juce::jmin (chunkOut, outLen - outDone);
            const int targetInEnd = juce::jmin ((int) paddedIn.size(),
                inLat + (int) std::llround ((double) (outDone + thisOut) * playbackRate));
            const int thisIn = juce::jmax (0, targetInEnd - inCursor);

            const float* inPtrs[1] = { paddedIn.data() + inCursor };
            float* outPtrs[1] = { rawOut.data() + outDone };
            stretch.process (inPtrs, thisIn, outPtrs, thisOut);

            inCursor += thisIn;
            outDone += thisOut;
        }

        if (outLat > 0)
        {
            float* flushPtrs[1] = { rawOut.data() + outLen };
            stretch.flush (flushPtrs, outLat, (float) playbackRate);
        }

        outMono.setSize (1, outLen, false, true, true);
        auto* dst = outMono.getWritePointer (0);
        for (int i = 0; i < outLen; ++i)
        {
            const float v = rawOut[(size_t) (outLat + i)];
            dst[i] = std::isfinite (v) ? v : 0.0f;
        }
    }

    void synthesizeSamplerInternal (const AnalyzedSpeech& speech,
                                    const SynthParams& params,
                                    juce::AudioBuffer<float>& outMono)
    {
        const int totalIn = speech.rawMono.getNumSamples();
        if (totalIn < 16)
        {
            outMono.setSize (1, 16, false, true, true);
            outMono.clear();
            return;
        }

        const int s0 = juce::jlimit (0, totalIn - 2, (int) std::floor (params.sliceStart * (double) totalIn));
        const int s1 = juce::jlimit (s0 + 2, totalIn, (int) std::ceil (params.sliceEnd * (double) totalIn));

        juce::AudioBuffer<float> slice (1, s1 - s0);
        slice.copyFrom (0, 0, speech.rawMono, 0, s0, s1 - s0);

        double ratio = std::pow (2.0, noteToSemitones (params.midiNote) / 12.0);
        if (params.forcePitch && speech.medianF0 > 40.0)
            ratio = juce::jlimit (0.25, 4.0, midiNoteToHz (params.midiNote) / speech.medianF0);

        const int resampledLen = juce::jmax (16, (int) std::llround ((double) slice.getNumSamples() / ratio));
        juce::AudioBuffer<float> pitched;
        audio::resample (slice, ratio, pitched, resampledLen);

        if (params.speechMode == SpeechMode::fit && params.targetDurationSeconds > 0.02)
        {
            // Use pure time-only Signalsmith Stretch so sampler timbre stays intact!
            AnalyzedSpeech tmp;
            tmp.rawMono = std::move (pitched);
            tmp.sampleRate = speech.sampleRate;
            SynthParams stretchOnly = params;
            stretchOnly.midiNote = kNaturalNote;
            stretchOnly.forcePitch = false;
            stretchOnly.formantShiftSemitones = 0.0;
            stretchOnly.formantLink = 0.0;
            stretchOnly.sliceStart = 0.0;
            stretchOnly.sliceEnd = 1.0;
            synthesizePolyStretchInternal (tmp, stretchOnly, outMono);
        }
        else if (params.speechMode == SpeechMode::chop && params.targetDurationSeconds > 0.02)
        {
            const int targetLen = juce::jlimit (64, pitched.getNumSamples(),
                (int) std::llround (params.targetDurationSeconds * speech.sampleRate));
            outMono.setSize (1, targetLen, false, true, true);
            outMono.copyFrom (0, 0, pitched, 0, 0, targetLen);
        }
        else
        {
            outMono = std::move (pitched);
        }
    }
}

bool isPolyphonicVoiceName (const juce::String& voiceIdOrName)
{
    const auto lower = voiceIdOrName.toLowerCase().trim();
    return lower == "organ"
        || lower.contains ("pipeorgan")
        || lower.contains ("pipe organ")
        || lower.contains ("bells")
        || lower.contains ("bubbles")
        || lower.contains ("boing")
        || lower.contains ("wobble")
        || lower.contains ("trinoids")
        || lower.contains ("zarvox");
}

std::shared_ptr<const AnalyzedSpeech> analyseSpeech (const juce::AudioBuffer<float>& rawMono,
                                                     double sampleRate,
                                                     bool runWorldAnalysis)
{
    auto res = std::make_shared<AnalyzedSpeech>();
    res->rawMono.makeCopyOf (rawMono);
    res->sampleRate = sampleRate;

    const int n = rawMono.getNumSamples();
    if (n < 256 || sampleRate <= 0.0)
        return res;

    if (! runWorldAnalysis)
    {
        const auto pt = analysePitch (rawMono, sampleRate);
        res->medianF0 = (double) pt.medianF0;
        return res;
    }

    const int fs = (int) std::lround (sampleRate);
    std::vector<double> x ((size_t) n);
    const auto* src = rawMono.getReadPointer (0);
    for (int i = 0; i < n; ++i)
        x[(size_t) i] = (double) src[i];

    constexpr double framePeriodMs = 5.0;
    res->framePeriodMs = framePeriodMs;

    {
        const juce::ScopedLock worldGuard (getWorldLock());

        // Harvest is WORLD's gold-standard pitch tracker for singing synthesis:
        // highly resistant to weak fundamentals (e.g. BadNews 65 Hz with loud H2/H6).
        HarvestOption hOpt;
        InitializeHarvestOption (&hOpt);
        hOpt.f0_floor = 48.0;
        hOpt.f0_ceil = 700.0;
        hOpt.frame_period = framePeriodMs;

        const int f0Len = GetSamplesForHarvest (fs, n, framePeriodMs);
        if (f0Len < 4)
            return res;

        res->f0Length = f0Len;
        res->temporalPositions.resize ((size_t) f0Len, 0.0);
        res->f0.resize ((size_t) f0Len, 0.0);

        Harvest (x.data(), n, fs, &hOpt, res->temporalPositions.data(), res->f0.data());

        CheapTrickOption ctOpt;
        InitializeCheapTrickOption (fs, &ctOpt);
        ctOpt.f0_floor = 48.0;
        ctOpt.fft_size = GetFFTSizeForCheapTrick (fs, &ctOpt);

        const int fftSize = ctOpt.fft_size;
        const int numBins = fftSize / 2 + 1;
        res->fftSize = fftSize;
        res->numBins = numBins;

        res->spectrogramFlat.resize ((size_t) f0Len * (size_t) numBins, 1.0e-12);
        res->aperiodicityFlat.resize ((size_t) f0Len * (size_t) numBins, 1.0);

        std::vector<double*> spPtrs ((size_t) f0Len);
        std::vector<double*> apPtrs ((size_t) f0Len);
        for (int i = 0; i < f0Len; ++i)
        {
            spPtrs[(size_t) i] = res->spectrogramFlat.data() + (size_t) i * (size_t) numBins;
            apPtrs[(size_t) i] = res->aperiodicityFlat.data() + (size_t) i * (size_t) numBins;
        }

        CheapTrick (x.data(), n, fs, res->temporalPositions.data(), res->f0.data(), f0Len, &ctOpt, spPtrs.data());

        D4COption d4cOpt;
        InitializeD4COption (&d4cOpt);
        d4cOpt.threshold = 0.85;
        D4C (x.data(), n, fs, res->temporalPositions.data(), res->f0.data(), f0Len, fftSize, &d4cOpt, apPtrs.data());
    }

    res->medianF0 = computeMedianF0 (res->f0);

    // Compute per-frame RMS energy and vowel-aware stretch weights.
    const int f0Len = res->f0Length;
    const int numBins = res->numBins;
    res->frameEnergy.resize ((size_t) f0Len, 0.0f);
    res->stretchWeight.resize ((size_t) f0Len, 0.08f);

    const int winSamples = juce::jmax (16, (int) std::lround (sampleRate * 0.015));
    float maxEnergy = 1.0e-6f;

    for (int f = 0; f < f0Len; ++f)
    {
        const int centre = (int) std::lround (res->temporalPositions[(size_t) f] * sampleRate);
        const int lo = juce::jmax (0, centre - winSamples / 2);
        const int hi = juce::jmin (n, centre + winSamples / 2);
        double sumSq = 0.0;
        for (int i = lo; i < hi; ++i)
            sumSq += (double) src[i] * (double) src[i];
        const float rms = hi > lo ? (float) std::sqrt (sumSq / (double) (hi - lo)) : 0.0f;
        res->frameEnergy[(size_t) f] = rms;
        maxEnergy = juce::jmax (maxEnergy, rms);
    }

    // Spectral flux on low/mid formant band (200..3200 Hz) to detect steady vowels vs transitions.
    const int bLo = juce::jlimit (1, numBins - 1, (int) std::lround (200.0 * (double) res->fftSize / sampleRate));
    const int bHi = juce::jlimit (bLo + 1, numBins, (int) std::lround (3200.0 * (double) res->fftSize / sampleRate));

    std::vector<float> rawWeight ((size_t) f0Len, 0.08f);
    for (int f = 0; f < f0Len; ++f)
    {
        if (res->f0[(size_t) f] <= 40.0)
            continue;

        const float relEnergy = res->frameEnergy[(size_t) f] / maxEnergy;
        if (relEnergy < 0.08f)
            continue;

        // Average aperiodicity in formant band (low = clean vowel, high = fricative/breathy).
        const double* ap = res->aperiodicityFlat.data() + (size_t) f * (size_t) numBins;
        double meanAp = 0.0;
        for (int b = bLo; b < bHi; ++b)
            meanAp += ap[b];
        meanAp /= (double) juce::jmax (1, bHi - bLo);

        // Spectral flux relative to previous frame.
        double flux = 0.0;
        if (f > 0)
        {
            const double* sp0 = res->spectrogramFlat.data() + (size_t) (f - 1) * (size_t) numBins;
            const double* sp1 = res->spectrogramFlat.data() + (size_t) f * (size_t) numBins;
            for (int b = bLo; b < bHi; ++b)
            {
                const double d = std::log (juce::jmax (1.0e-12, sp1[b]))
                               - std::log (juce::jmax (1.0e-12, sp0[b]));
                flux += std::abs (d);
            }
            flux /= (double) juce::jmax (1, bHi - bLo);
        }

        const float periodicityScore = (float) juce::jlimit (0.0, 1.0, (0.65 - meanAp) / 0.55);
        const float stabilityScore = (float) std::exp (-flux * 1.4);
        const float energyScore = juce::jlimit (0.0f, 1.0f, (relEnergy - 0.08f) / 0.35f);

        rawWeight[(size_t) f] = 0.08f + 0.92f * periodicityScore * stabilityScore * energyScore;
    }

    // Smooth weights over 5 frames (25 ms) so time warp changes smoothly.
    for (int f = 0; f < f0Len; ++f)
    {
        float sum = 0.0f;
        int cnt = 0;
        for (int k = juce::jmax (0, f - 2); k <= juce::jmin (f0Len - 1, f + 2); ++k)
        {
            sum += rawWeight[(size_t) k];
            ++cnt;
        }
        res->stretchWeight[(size_t) f] = cnt > 0 ? sum / (float) cnt : 0.08f;
    }

    res->hasWorld = (res->medianF0 > 40.0);
    return res;
}

std::vector<double> findSyllableBoundaries (const AnalyzedSpeech& speech, int numSyllables)
{
    std::vector<double> bounds;
    if (numSyllables <= 1)
        return { 0.0, 1.0 };

    bounds.reserve ((size_t) numSyllables + 1);
    bounds.push_back (0.0);

    // Use energy valleys near the expected equal divisions to slice cleanly between syllables.
    const int numFrames = (int) speech.frameEnergy.size();
    if (numFrames >= numSyllables * 6)
    {
        for (int s = 1; s < numSyllables; ++s)
        {
            const double ideal = (double) s / (double) numSyllables;
            const int centre = (int) std::lround (ideal * (double) numFrames);
            const int radius = juce::jmax (2, (int) std::lround (0.35 * (double) numFrames / (double) numSyllables));

            const int lo = juce::jmax (2, centre - radius);
            const int hi = juce::jmin (numFrames - 3, centre + radius);

            int bestF = centre;
            float bestScore = 1.0e9f;
            for (int f = lo; f <= hi; ++f)
            {
                // Prefer low energy or unvoiced frames near the ideal split point.
                const float distPenalty = 0.15f * std::abs ((float) (f - centre)) / (float) juce::jmax (1, radius);
                const float voicedPenalty = (f < (int) speech.f0.size() && speech.f0[(size_t) f] > 40.0) ? 0.12f : 0.0f;
                const float score = speech.frameEnergy[(size_t) f] + distPenalty + voicedPenalty;
                if (score < bestScore)
                {
                    bestScore = score;
                    bestF = f;
                }
            }

            const double pos = juce::jlimit (bounds.back() + 0.05, 1.0 - 0.05 * (double) (numSyllables - s),
                                             (double) bestF / (double) numFrames);
            bounds.push_back (pos);
        }
    }
    else
    {
        for (int s = 1; s < numSyllables; ++s)
            bounds.push_back ((double) s / (double) numSyllables);
    }

    bounds.push_back (1.0);
    return bounds;
}

void synthesizeVocal (const AnalyzedSpeech& speech,
                      const SynthParams& params,
                      juce::AudioBuffer<float>& outMono)
{
    SynthEngineMode effective = params.engineMode;

    if (effective == SynthEngineMode::autoEngine)
    {
        if (isPolyphonicVoiceName (params.voiceNameHint) || ! speech.hasWorld)
            effective = SynthEngineMode::polyStretch;
        else
            effective = SynthEngineMode::vocalWorld;
    }

    if (effective == SynthEngineMode::vocalWorld && speech.hasWorld)
    {
        synthesizeWorldInternal (speech, params, outMono);
        return;
    }

    if (effective == SynthEngineMode::samplerVarispeed)
    {
        synthesizeSamplerInternal (speech, params, outMono);
        return;
    }

    synthesizePolyStretchInternal (speech, params, outMono);
}

} // namespace dmt
