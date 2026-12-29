#include "Synth.h"

static constexpr int numPads = 9, numLayers = 3, numRR = 4;
static const char* padNames[numPads] = { "Kick","Snare","Hat Cl","Hat Op","Rack Tom","Floor Tom","China","Crash","Sub Drop" };
static const int padNotes[numPads]   = { 36, 38, 42, 46, 48, 43, 52, 49, 33 };
static const char* knobIds[4]   = { "level", "tune", "synth", "sample" };
static const char* knobNames[4] = { "Level", "Tune", "Synth", "Sample" };

struct Sample { juce::AudioBuffer<float> audio; double rate = 44100; };
struct Voice  { const juce::AudioBuffer<float>* buf = nullptr; double pos = 0, step = 1; float gain = 0; int pad = 0; };

class AbyssKit : public juce::AudioProcessor
{
public:
    juce::AudioProcessorValueTreeState params;
    std::atomic<int> audition { 0 };

    AbyssKit() : AudioProcessor (BusesProperties().withOutput ("Out", juce::AudioChannelSet::stereo(), true)),
                 params (*this, nullptr, "state", layout()) {}

    static juce::AudioProcessorValueTreeState::ParameterLayout layout()
    {
        juce::AudioProcessorValueTreeState::ParameterLayout l;
        auto add = [&l] (juce::String id, juce::String name, float lo, float hi, float def)
        { l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id, 1 }, name, lo, hi, def)); };
        for (int p = 0; p < numPads; ++p)
        {
            const float ranges[4][3] = { {0,1.5f,1}, {-12,12,0}, {0,1,1}, {0,1,1} };
            for (int k = 0; k < 4; ++k)
                add (knobIds[k] + juce::String (p), juce::String (padNames[p]) + " " + knobNames[k],
                     ranges[k][0], ranges[k][1], ranges[k][2]);
        }
        add ("drive", "Drive", 1, 8, 2);
        add ("room", "Room", 0, 1, 0.2f);
        return l;
    }
    float get (const juce::String& id) { return params.getRawParameterValue (id)->load(); }

    void prepareToPlay (double sr, int) override
    {
        voices = {};
        hostRate = sr;
        for (int p = 0; p < numPads; ++p)
            for (int v = 0; v < numLayers; ++v)
                for (int r = 0; r < numRR; ++r)
                    synth[p][v][r] = renderDrum (p, v, r, sr);
        reverb.setSampleRate (sr);
        reverb.reset();
    }
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& l) const override
    { return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo(); }

    // Filenames containing _v1, _v2, _v3 go to soft, medium, hard. Untagged files cover all layers.
    // Several files in the same layer take turns (round robin).
    void loadSamples (int pad, const juce::Array<juce::File>& files)
    {
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        std::array<std::vector<std::shared_ptr<Sample>>, numLayers> fresh;
        juce::StringArray paths;
        for (auto& f : files)
        {
            std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (f));
            if (reader == nullptr) continue;
            auto s = std::make_shared<Sample>();
            const int len = (int) juce::jmin (reader->lengthInSamples, (juce::int64) (reader->sampleRate * 10));
            s->audio.setSize ((int) juce::jmin (2u, reader->numChannels), len);
            reader->read (&s->audio, 0, len, 0, true, true);
            s->rate = reader->sampleRate;
            const auto name = f.getFileNameWithoutExtension().toLowerCase();
            const bool tagged = name.contains ("_v1") || name.contains ("_v2") || name.contains ("_v3");
            for (int v = 0; v < numLayers; ++v)
                if (! tagged || name.contains ("_v" + juce::String (v + 1))) fresh[v].push_back (s);
            paths.add (f.getFullPathName());
        }
        const juce::ScopedLock sl (getCallbackLock());
        voices = {};
        samples[pad] = std::move (fresh);
        params.state.setProperty ("files" + juce::String (pad), paths.joinIntoString ("|"), nullptr);
    }

    void trigger (int pad, float vel)
    {
        const int layer = vel < 0.45f ? 0 : vel < 0.8f ? 1 : 2;
        const int count = rr[pad]++;
        const float gain = get ("level" + juce::String (pad)) * (0.25f + 0.75f * std::pow (vel, 1.5f));
        const double tune = std::pow (2.0, get ("tune" + juce::String (pad)) / 12.0);
        if (pad == 2) for (auto& v : voices) if (v.pad == 3) v.buf = nullptr;   // closed hat chokes open

        start (&synth[pad][layer][count % numRR], tune, gain * get ("synth" + juce::String (pad)), pad);
        auto& list = samples[pad][layer];
        if (! list.empty())
        {
            auto& s = *list[(size_t) count % list.size()];
            start (&s.audio, tune * s.rate / hostRate, gain * get ("sample" + juce::String (pad)), pad);
        }
    }
    void start (const juce::AudioBuffer<float>* b, double step, float gain, int pad)
    {
        if (gain <= 0) return;
        for (auto& v : voices) if (v.buf == nullptr) { v = { b, 0, step, gain, pad }; return; }
        voices[(size_t) (steal++ % (int) voices.size())] = { b, 0, step, gain, pad };
    }

    void render (juce::AudioBuffer<float>& out, int from, int to)
    {
        for (auto& v : voices)
            for (int i = from; i < to && v.buf != nullptr; ++i)
            {
                const int n = (int) v.pos;
                if (n + 1 >= v.buf->getNumSamples()) { v.buf = nullptr; break; }
                const float frac = (float) (v.pos - n);
                for (int c = 0; c < 2; ++c)
                {
                    auto* d = v.buf->getReadPointer (juce::jmin (c, v.buf->getNumChannels() - 1));
                    out.addSample (c, i, v.gain * (d[n] + frac * (d[n + 1] - d[n])));
                }
                v.pos += v.step;
            }
    }

    void processBlock (juce::AudioBuffer<float>& out, juce::MidiBuffer& midi) override
    {
        juce::ScopedNoDenormals noDenormals;
        out.clear();
        const int hits = audition.exchange (0);
        for (int p = 0; p < numPads; ++p) if (hits & (1 << p)) trigger (p, 0.9f);

        int done = 0;
        for (const auto meta : midi)
        {
            const auto m = meta.getMessage();
            if (! m.isNoteOn()) continue;
            const int at = juce::jlimit (done, out.getNumSamples(), meta.samplePosition);
            render (out, done, at); done = at;
            int note = m.getNoteNumber();
            if (note == 35) note = 36;
            if (note == 40) note = 38;
            for (int p = 0; p < numPads; ++p) if (note == padNotes[p]) trigger (p, m.getFloatVelocity());
        }
        render (out, done, out.getNumSamples());

        const float drive = get ("drive"), norm = 0.9f / std::tanh (drive);
        for (int c = 0; c < 2; ++c)
        {
            auto* d = out.getWritePointer (c);
            for (int i = 0; i < out.getNumSamples(); ++i) d[i] = norm * std::tanh (drive * 0.6f * d[i]);
        }
        juce::Reverb::Parameters rp;
        rp.roomSize = 0.75f; rp.damping = 0.4f; rp.wetLevel = get ("room") * 0.4f; rp.dryLevel = 0.5f;
        reverb.setParameters (rp);
        reverb.processStereo (out.getWritePointer (0), out.getWritePointer (1), out.getNumSamples());
    }

    void getStateInformation (juce::MemoryBlock& data) override
    { if (auto xml = params.copyState().createXml()) copyXmlToBinary (*xml, data); }
    void setStateInformation (const void* data, int size) override
    {
        auto xml = getXmlFromBinary (data, size);
        if (xml == nullptr) return;
        params.replaceState (juce::ValueTree::fromXml (*xml));
        for (int p = 0; p < numPads; ++p)
        {
            juce::Array<juce::File> files;
            for (auto& path : juce::StringArray::fromTokens (params.state["files" + juce::String (p)].toString(), "|", ""))
                if (juce::File (path).existsAsFile()) files.add (juce::File (path));
            loadSamples (p, files);
        }
    }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Abyss Kit"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 4.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

private:
    juce::AudioBuffer<float> synth[numPads][numLayers][numRR];
    std::array<std::vector<std::shared_ptr<Sample>>, numLayers> samples[numPads];
    std::array<Voice, 48> voices {};
    int rr[numPads] = {}, steal = 0;
    double hostRate = 44100;
    juce::Reverb reverb;
};

class Editor : public juce::AudioProcessorEditor, public juce::FileDragAndDropTarget
{
    static constexpr int colW = 100;
    AbyssKit& proc;
    juce::TextButton pads[numPads], load[numPads], clear[numPads];
    juce::Slider knobs[numPads][4], drive, room;
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>> links;
    std::unique_ptr<juce::FileChooser> chooser;

    void addKnob (juce::Slider& s, const juce::String& id)
    {
        s.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        s.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        s.setPopupDisplayEnabled (true, true, this);
        s.setColour (juce::Slider::rotarySliderFillColourId, juce::Colour (0xffb3121f));
        addAndMakeVisible (s);
        links.push_back (std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (proc.params, id, s));
    }
public:
    Editor (AbyssKit& p) : AudioProcessorEditor (p), proc (p)
    {
        for (int i = 0; i < numPads; ++i)
        {
            pads[i].setButtonText (padNames[i]);
            pads[i].onClick = [this, i] { proc.audition.fetch_or (1 << i); };
            load[i].setButtonText ("Load");
            load[i].onClick = [this, i]
            {
                chooser = std::make_unique<juce::FileChooser> ("Choose samples", juce::File(), "*.wav;*.aif;*.aiff;*.flac");
                chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                                      | juce::FileBrowserComponent::canSelectMultipleItems,
                                      [this, i] (const juce::FileChooser& c)
                                      { if (! c.getResults().isEmpty()) proc.loadSamples (i, c.getResults()); });
            };
            clear[i].setButtonText ("Clear");
            clear[i].onClick = [this, i] { proc.loadSamples (i, {}); };
            addAndMakeVisible (pads[i]); addAndMakeVisible (load[i]); addAndMakeVisible (clear[i]);
            for (int k = 0; k < 4; ++k) addKnob (knobs[i][k], knobIds[k] + juce::String (i));
        }
        addKnob (drive, "drive"); addKnob (room, "room");
        setSize (numPads * colW, 560);
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff0d0b0e));
        g.setColour (juce::Colour (0xffd8d0c0));
        g.setFont (26.0f);
        g.drawText ("ABYSS KIT", 14, 8, 300, 40, juce::Justification::centredLeft);
        g.setFont (13.0f);
        for (int i = 0; i < numPads; ++i)
            for (int k = 0; k < 4; ++k)
                g.drawText (knobNames[k], i * colW, 100 + k * 90 + 62, colW, 16, juce::Justification::centred);
        g.drawText ("Drive", getWidth() - 160, 44, 70, 14, juce::Justification::centred);
        g.drawText ("Room", getWidth() - 80, 44, 70, 14, juce::Justification::centred);
    }
    void resized() override
    {
        drive.setBounds (getWidth() - 150, 2, 50, 44);
        room.setBounds (getWidth() - 70, 2, 50, 44);
        for (int i = 0; i < numPads; ++i)
        {
            const int x = i * colW + 5;
            pads[i].setBounds (x, 64, colW - 10, 32);
            for (int k = 0; k < 4; ++k) knobs[i][k].setBounds (x + 14, 100 + k * 90, 62, 62);
            load[i].setBounds (x, 476, colW - 10, 28);
            clear[i].setBounds (x, 510, colW - 10, 28);
        }
    }
    bool isInterestedInFileDrag (const juce::StringArray&) override { return true; }
    void filesDropped (const juce::StringArray& names, int x, int) override
    {
        juce::Array<juce::File> files;
        for (auto& n : names) files.add (juce::File (n));
        proc.loadSamples (juce::jlimit (0, numPads - 1, x / colW), files);
    }
};

juce::AudioProcessorEditor* AbyssKit::createEditor() { return new Editor (*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new AbyssKit(); }
