#include <juce_audio_processors/juce_audio_processors.h>
#include "Engine.h"

using namespace juce;
// The VST3 shell. All of the sound is in Engine.h, Stage.h and Patches.h.
class Felt final : public AudioProcessor {
    felt::Engine engine;
    AudioParameterFloat* master = nullptr;
    std::array<AudioParameterFloat*,felt::SoundCount> knobs{};
public:
    Felt(): AudioProcessor(BusesProperties().withOutput("Stereo",AudioChannelSet::stereo(),true)) {
        const auto contents = File::getSpecialLocation(File::currentExecutableFile).getParentDirectory().getParentDirectory();
        const auto path = contents.getChildFile("Resources/Felt.bank").getFullPathName();
        engine.loadBank(std::filesystem::path(path.toWideCharPointer()));
        // Every number of a Sound is a parameter, so hosts can set, move and store it.
        for(int i=0;i<felt::SoundCount;++i) {
            const auto& p=felt::soundParams()[i];
            addParameter(knobs[i]=new AudioParameterFloat(ParameterID(p.name,1),p.name,NormalisableRange<float>(p.low,p.high),p.neutral));
        }
        // Playback gain belongs to the host, independent of saved piano voicing.
        addParameter(master = new AudioParameterFloat(ParameterID("Playback gain",1),"Playback gain",0.f,1.f,1.f));
    }
    void hear() {
        felt::Sound s;
        for(int i=0;i<felt::SoundCount;++i) {
            // A host sends parameters as 0 to 1 in single precision. What lands on Neutral is Neutral.
            const auto& p=felt::soundParams()[i];
            const float v=knobs[i]->get();
            if(std::abs(v-p.neutral)>2e-6f*(p.high-p.low)) s.set(i,v);
        }
        engine.sound(s);
    }
    bool isBusesLayoutSupported(const BusesLayout& l) const override {return l.getMainOutputChannelSet()==AudioChannelSet::stereo();}
    void prepareToPlay(double sr,int) override {engine.prepare(sr); engine.setMaster(master->get(),0); hear();}
    void releaseResources() override {}
    void processBlock(AudioBuffer<float>& b,MidiBuffer& events) override {
        ScopedNoDenormals guard;
        hear();
        engine.setMaster(master->get(),b.getNumSamples());
        int at=0;
        const int n=b.getNumSamples();
        auto until=[&](int next) {
            if(next>at) engine.render(b.getWritePointer(0,at),b.getWritePointer(1,at),next-at);
            at=std::max(at,next);
        };
        for(const auto event:events) {
            until(jlimit(0,n,event.samplePosition));
            const auto m=event.getMessage();
            const int c=m.getChannel()-1;
            if(m.isNoteOn()) engine.noteOn(c,m.getNoteNumber(),m.getVelocity());
            else if(m.isNoteOff()) engine.noteOff(c,m.getNoteNumber());
            else if(m.isProgramChange()) engine.program(c,m.getProgramChangeNumber());
            else if(m.isPitchWheel()) engine.bend(c,m.getPitchWheelValue());
            // VST3 has no program change, so hosts can also choose the sound with CC119.
            else if(m.isController() && m.getControllerNumber()==119) engine.program(c,m.getControllerValue());
            else if(m.isController()) engine.control(c,m.getControllerNumber(),m.getControllerValue());
        }
        until(n);
        events.clear();
    }
    const String getName() const override{return "Felt";}
    bool acceptsMidi() const override{return true;}
    bool producesMidi() const override{return false;}
    bool isMidiEffect() const override{return false;}
    double getTailLengthSeconds() const override{return 10;}
    bool hasEditor() const override{return false;}
    AudioProcessorEditor* createEditor() override{return nullptr;}
    int getNumPrograms() override{return 1;}
    int getCurrentProgram() override{return 0;}
    void setCurrentProgram(int) override{}
    const String getProgramName(int) override{return "Felt";}
    void changeProgramName(int,const String&) override{}
    void getStateInformation(MemoryBlock& out) override{
        felt::Sound s;
        for(int i=0;i<felt::SoundCount;++i) s.set(i,knobs[i]->get());
        const auto text=s.text(); out.replaceAll(text.data(),text.size());
    }
    void setStateInformation(const void* data,int size) override{
        felt::Sound s;
        if(s.parse(std::string(static_cast<const char*>(data),size_t(size))))
            for(int i=0;i<felt::SoundCount;++i) *knobs[i]=s[i];
    }
};
AudioProcessor* JUCE_CALLTYPE createPluginFilter(){return new Felt;}
