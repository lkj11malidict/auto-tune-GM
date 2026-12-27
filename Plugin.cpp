#include <juce_audio_utils/juce_audio_utils.h>
#include <array>
#include <vector>
#include <cmath>

class AutoTune : public juce::AudioProcessor
{
public:
    AutoTune()
        : AudioProcessor(BusesProperties().withInput("In", juce::AudioChannelSet::stereo())
                                          .withOutput("Out", juce::AudioChannelSet::stereo())),
          params(*this, nullptr, "p", layout()) {}

    static juce::AudioProcessorValueTreeState::ParameterLayout layout()
    {
        using Choice = juce::AudioParameterChoice;
        juce::AudioProcessorValueTreeState::ParameterLayout l;
        l.add(std::make_unique<Choice>(juce::ParameterID{"key", 1}, "Key",
              juce::StringArray{"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"}, 9));
        l.add(std::make_unique<Choice>(juce::ParameterID{"scale", 1}, "Scale", juce::StringArray{"Major","Minor"}, 1));
        l.add(std::make_unique<Choice>(juce::ParameterID{"style", 1}, "Style", juce::StringArray{"Garcon Maigre","Autosport"}, 0));
        l.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"mix", 1}, "Mix", 0.0f, 1.0f, 1.0f));
        return l;
    }

    void prepareToPlay(double rate, int) override
    {
        sr = rate;
        history.assign(4096, 0.0f);
        delay.assign((size_t) (sr * 0.1), 0.0f);
        frame.assign(4096, 0.0f);
        diff.assign((size_t) (sr / 70.0) + 2, 0.0f);
        hp.reset(); lp.reset(); reverb.reset(); reverb.setSampleRate(sr);
        hPos = dPos = count = 0; phase = 0.0; shift = target = 0.0f;
    }
    void releaseResources() override {}

    bool isBusesLayoutSupported(const BusesLayout& b) const override
    {
        auto out = b.getMainOutputChannelSet();
        return out == b.getMainInputChannelSet()
            && (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo());
    }

    void processBlock(juce::AudioBuffer<float>& buf, juce::MidiBuffer&) override
    {
        juce::ScopedNoDenormals noDenormals;
        const bool gm = params.getRawParameterValue("style")->load() < 0.5f;
        const float mix = params.getRawParameterValue("mix")->load();
        const float depth = gm ? 0.85f : 0.5f;
        const float glide = 1.0f - std::exp(-1.0f / (float) (sr * (gm ? 0.015 : 0.09)));
        const float drive = gm ? 1.8f : 2.5f;

        hp.setCoefficients(juce::IIRCoefficients::makeHighPass(sr, gm ? 120.0 : 90.0));
        lp.setCoefficients(juce::IIRCoefficients::makeLowPass(sr, gm ? 10000.0 : 12000.0));
        juce::Reverb::Parameters r;
        r.roomSize = gm ? 0.35f : 0.85f;
        r.damping = gm ? 0.7f : 0.45f;
        r.wetLevel = gm ? 0.08f : 0.22f;
        r.dryLevel = 0.5f;
        reverb.setParameters(r);

        const int n = buf.getNumSamples(), ch = buf.getNumChannels();
        const int size = (int) delay.size();
        const double window = sr * 0.03;

        for (int i = 0; i < n; ++i)
        {
            float in = 0.0f;
            for (int c = 0; c < ch; ++c) in += buf.getSample(c, i);
            in /= (float) ch;

            history[(size_t) hPos] = in;
            hPos = (hPos + 1) % 4096;
            if (++count >= 256) { count = 0; analyse(); }

            shift += glide * (target * depth - shift);
            const double ratio = std::pow(2.0, shift / 12.0);

            delay[(size_t) dPos] = in;
            phase += (1.0 - ratio) / window;
            phase -= std::floor(phase);

            float tuned = 0.0f;
            for (int t = 0; t < 2; ++t)
            {
                double p = phase + 0.5 * t;
                p -= std::floor(p);
                double pos = dPos - p * window;
                if (pos < 0) pos += size;
                const int a = (int) pos;
                const float frac = (float) (pos - a);
                const float s = delay[(size_t) (a % size)] * (1.0f - frac) + delay[(size_t) ((a + 1) % size)] * frac;
                const float g = (float) std::sin(juce::MathConstants<double>::pi * p);
                tuned += s * g * g;
            }
            dPos = (dPos + 1) % size;

            float v = in + mix * (tuned - in);
            v = lp.processSingleSampleRaw(hp.processSingleSampleRaw(v));
            v = std::tanh(v * drive) / drive;
            for (int c = 0; c < ch; ++c) buf.setSample(c, i, v);
        }

        if (ch == 2) reverb.processStereo(buf.getWritePointer(0), buf.getWritePointer(1), n);
        else reverb.processMono(buf.getWritePointer(0), n);
    }

    juce::AudioProcessorEditor* createEditor() override { return new juce::GenericAudioProcessorEditor(*this); }
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "AutoTune GM"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 4.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock& d) override
    {
        if (auto xml = params.copyState().createXml()) copyXmlToBinary(*xml, d);
    }
    void setStateInformation(const void* data, int bytes) override
    {
        if (auto xml = getXmlFromBinary(data, bytes)) params.replaceState(juce::ValueTree::fromXml(*xml));
    }

private:
    // Определение высоты голоса (YIN)
    void analyse()
    {
        const int w = 1024, maxLag = (int) diff.size() - 1, minLag = (int) (sr / 800.0);
        const int len = w + maxLag;
        if (len > 4096) return;
        for (int i = 0; i < len; ++i) frame[(size_t) i] = history[(size_t) ((hPos - len + i + 4096) % 4096)];

        float sum = 0.0f;
        int best = 0;
        for (int lag = 1; lag <= maxLag; ++lag)
        {
            float d = 0.0f;
            for (int i = 0; i < w; ++i) { const float x = frame[(size_t) i] - frame[(size_t) (i + lag)]; d += x * x; }
            sum += d;
            diff[(size_t) lag] = sum > 0.0f ? d * (float) lag / sum : 1.0f;
        }
        for (int lag = juce::jmax(2, minLag); lag < maxLag; ++lag)
            if (diff[(size_t) lag] < 0.15f && diff[(size_t) lag] <= diff[(size_t) (lag + 1)]) { best = lag; break; }

        if (best == 0) { target = 0.0f; return; }   // нет ноты: не трогаем

        const float a = diff[(size_t) (best - 1)], b = diff[(size_t) best], c = diff[(size_t) (best + 1)];
        const float den = a - 2.0f * b + c;
        const double period = best + (den != 0.0f ? 0.5f * (a - c) / den : 0.0f);
        const double note = 69.0 + 12.0 * std::log2(sr / period / 440.0);

        const std::array<int, 7> major {0,2,4,5,7,9,11}, minor {0,2,3,5,7,8,10};
        const auto& scale = params.getRawParameterValue("scale")->load() < 0.5f ? major : minor;
        const int key = (int) params.getRawParameterValue("key")->load();

        double nearest = 0.0, dist = 100.0;
        for (int m = (int) note - 3; m <= (int) note + 3; ++m)
            for (int step : scale)
                if (((m - key) % 12 + 12) % 12 == step && std::abs(m - note) < dist)
                    { dist = std::abs(m - note); nearest = m; }
        target = (float) (nearest - note);
    }

    juce::AudioProcessorValueTreeState params;
    std::vector<float> history, delay, frame, diff;
    juce::IIRFilter hp, lp;
    juce::Reverb reverb;
    double sr = 44100.0, phase = 0.0;
    float shift = 0.0f, target = 0.0f;
    int hPos = 0, dPos = 0, count = 0;
};

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new AutoTune(); }
