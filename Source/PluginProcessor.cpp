#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "BinaryData.h"
#include <juce_audio_formats/juce_audio_formats.h>

namespace
{
    uint16_t bits (std::initializer_list<int> notes)
    {
        uint16_t m = 0;
        for (int n : notes) m = uint16_t (m | (1u << n));
        return m;
    }
}

const juce::StringArray& JulengineProcessor::keyNames()
{
    static const juce::StringArray names { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    return names;
}

const juce::StringArray& JulengineProcessor::scaleNames()
{
    static const juce::StringArray names { "Chromatique", "Majeur", "Mineur", "Mineur harmonique",
                                           "Penta majeure", "Penta mineure", "Blues" };
    return names;
}

uint16_t JulengineProcessor::scaleMask (int scaleIndex)
{
    switch (scaleIndex)
    {
        case 1:  return jul::ScaleQuantizer::kMajor;
        case 2:  return jul::ScaleQuantizer::kMinor;
        case 3:  return bits ({ 0, 2, 3, 5, 7, 8, 11 });
        case 4:  return bits ({ 0, 2, 4, 7, 9 });
        case 5:  return bits ({ 0, 3, 5, 7, 10 });
        case 6:  return bits ({ 0, 3, 5, 6, 7, 10 });
        default: return jul::ScaleQuantizer::kChromatic;
    }
}

juce::AudioProcessorValueTreeState::ParameterLayout JulengineProcessor::createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;

    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { "key", 1 }, "Tonalite", keyNames(), 0));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { "scale", 1 }, "Gamme", scaleNames(), 1));

    NormalisableRange<float> retuneRange (0.0f, 400.0f, 0.1f);
    retuneRange.setSkewForCentre (50.0f);
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { "retune", 1 }, "Retune", retuneRange, 0.0f,
                                                       AudioParameterFloatAttributes().withLabel ("ms")));

    layout.add (std::make_unique<AudioParameterInt> (ParameterID { "transpose", 1 }, "Transpose", -12, 12, 0,
                                                     AudioParameterIntAttributes().withLabel ("st")));

    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { "voice", 1 }, "Voix",
                                                        StringArray { "Grave (60-600 Hz)", "Medium (110-800 Hz)",
                                                                      "Aigue (160-1200 Hz)", "Large (60-1600 Hz)" },
                                                        3));

    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { "mix", 1 }, "Mix",
                                                       NormalisableRange<float> (0.0f, 100.0f, 0.1f), 100.0f,
                                                       AudioParameterFloatAttributes().withLabel ("%")));
    return layout;
}

JulengineProcessor::JulengineProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMS", createLayout())
{
    pKey = apvts.getRawParameterValue ("key");
    pScale = apvts.getRawParameterValue ("scale");
    pRetune = apvts.getRawParameterValue ("retune");
    pTranspose = apvts.getRawParameterValue ("transpose");
    pVoice = apvts.getRawParameterValue ("voice");
    pMix = apvts.getRawParameterValue ("mix");
    loadOvenis();
}

void JulengineProcessor::loadOvenis()
{
    juce::WavAudioFormat wav;
    auto stream = std::make_unique<juce::MemoryInputStream> (BinaryData::ovenis_wav, (size_t) BinaryData::ovenis_wavSize, false);
    std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (stream.release(), true));
    if (reader == nullptr || reader->lengthInSamples <= 0) return;

    ovenisRate = reader->sampleRate;
    ovenis.setSize ((int) juce::jmin (2u, reader->numChannels), (int) reader->lengthInSamples);
    reader->read (&ovenis, 0, (int) reader->lengthInSamples, 0, true, ovenis.getNumChannels() > 1);
}

void JulengineProcessor::mixOvenis (juce::AudioBuffer<float>& buffer, int numCh, int numSamples)
{
    if (ovenisRequest.exchange (false)) ovenisPos = 0.0;
    const int len = ovenis.getNumSamples();
    if (ovenisPos < 0.0 || len == 0) return;

    // resample to the host rate (linear interpolation)
    const double step = ovenisRate / fs;
    for (int i = 0; i < numSamples; ++i)
    {
        const int i0 = (int) ovenisPos;
        if (i0 + 1 >= len) { ovenisPos = -1.0; return; }
        const float frac = (float) (ovenisPos - i0);
        for (int ch = 0; ch < numCh; ++ch)
        {
            const float* s = ovenis.getReadPointer (juce::jmin (ch, ovenis.getNumChannels() - 1));
            buffer.getWritePointer (ch)[i] += s[i0] + frac * (s[i0 + 1] - s[i0]);
        }
        ovenisPos += step;
    }
}

bool JulengineProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;
    return layouts.getMainInputChannelSet() == out;
}

void JulengineProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    fs = sampleRate;

    // One engine per voice range, allocated here so the audio thread never allocates.
    int maxLatency = 0;
    for (int v = 0; v < 4; ++v)
    {
        engines[(size_t) v] = std::make_unique<jul::PitchCorrector> (sampleRate, v);
        maxLatency = std::max (maxLatency, (int) std::lround (engines[(size_t) v]->latencySamples()));
    }

    dryDelay.setSize (2, maxLatency + 1);
    dryDelay.clear();
    dryWrite = 0;

    mono.assign ((size_t) samplesPerBlock, 0.0f);
    wet.assign ((size_t) samplesPerBlock, 0.0f);
    levelSmooth = 0.0f;

    activeVoice = -1;
    selectVoice ((int) pVoice->load());
}

void JulengineProcessor::selectVoice (int voice)
{
    voice = juce::jlimit (0, 3, voice);
    if (voice == activeVoice) return;
    activeVoice = voice;
    engines[(size_t) voice]->reset();
    dryDelaySamples = (int) std::lround (engines[(size_t) voice]->latencySamples());
    setLatencySamples (dryDelaySamples);
}

void JulengineProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int numSamples = buffer.getNumSamples();
    const int numCh = juce::jmin (getTotalNumInputChannels(), getTotalNumOutputChannels(), 2);
    for (int ch = numCh; ch < getTotalNumOutputChannels(); ++ch)
        buffer.clear (ch, 0, numSamples);
    if (numCh == 0 || numSamples == 0) return;

    // Hosts may occasionally send a block larger than announced.
    if ((size_t) numSamples > mono.size())
    {
        mono.resize ((size_t) numSamples);
        wet.resize ((size_t) numSamples);
    }

    selectVoice ((int) pVoice->load());
    auto& engine = *engines[(size_t) activeVoice];
    engine.setRoot ((int) pKey->load());
    engine.setScaleMask (scaleMask ((int) pScale->load()));
    engine.setRetuneTimeMs (pRetune->load());
    engine.setTransposeSemitones (pTranspose->load());
    const float mix = pMix->load() * 0.01f;

    // The engine is mono: sum the input channels.
    double energy = 0.0;
    for (int i = 0; i < numSamples; ++i)
    {
        float s = 0.0f;
        for (int ch = 0; ch < numCh; ++ch) s += buffer.getReadPointer (ch)[i];
        s /= (float) numCh;
        mono[(size_t) i] = s;
        energy += double (s) * s;
    }
    engine.process (mono.data(), wet.data(), (size_t) numSamples);

    // Output = processed signal + dry signal delayed by the engine latency.
    const int dlen = dryDelay.getNumSamples();
    int w = dryWrite;
    for (int i = 0; i < numSamples; ++i)
    {
        const int r = (w - dryDelaySamples + dlen) % dlen;
        for (int ch = 0; ch < numCh; ++ch)
        {
            float* io = buffer.getWritePointer (ch);
            float* d = dryDelay.getWritePointer (ch);
            d[w] = io[i];
            io[i] = mix * wet[(size_t) i] + (1.0f - mix) * d[r];
        }
        w = (w + 1) % dlen;
    }
    dryWrite = w;

    // mixed in after processing so the clip itself is not pitch-corrected
    mixOvenis (buffer, numCh, numSamples);

    const float rms = (float) std::sqrt (energy / numSamples);
    levelSmooth = juce::jmax (rms, levelSmooth * 0.8f);
    const float db = juce::Decibels::gainToDecibels (levelSmooth, -100.0f);
    inputLevelDb.store (db);
    const double period = engine.lastPeriod();
    detectedHz.store (db > -50.0f && period > 0.0 ? float (fs / period) : 0.0f);
    currentShift.store ((float) engine.currentShift());
}

void JulengineProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto xml = apvts.copyState().createXml())
        copyXmlToBinary (*xml, destData);
}

void JulengineProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

juce::AudioProcessorEditor* JulengineProcessor::createEditor()
{
    return new JulengineEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new JulengineProcessor();
}
