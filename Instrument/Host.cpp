#include <juce_audio_utils/juce_audio_utils.h>
#include <atomic>
#include <chrono>
#include <array>
#include <fstream>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>
#include "Sound.h"
#include "InterfaceSound.h"
using namespace juce;

// "seconds status data1 data2"
static bool parseEvent(std::istream& in, double& time, MidiMessage& message) {
    int status,a,b;
    if(!(in>>time>>status>>a>>b) || status<0x80 || status>0xef) return false;
    a=jlimit(0,127,a); b=jlimit(0,127,b);
    const int channel=(status&15)+1;
    switch(status&0xf0) {
    case 0x90: message=b ? MidiMessage::noteOn(channel,a,(uint8)b) : MidiMessage::noteOff(channel,a); return true;
    case 0x80: message=MidiMessage::noteOff(channel,a,(uint8)b); return true;
    case 0xb0: message=MidiMessage::controllerEvent(channel,a,b); return true;
    case 0xc0: message=MidiMessage::controllerEvent(channel,119,a); return true;   // see Felt.cpp
    case 0xe0: message=MidiMessage::pitchWheel(channel,a|(b<<7)); return true;
    default: return false;
    }
}

// Sets how the piano sounds, through the parameters of the plugin. Safe while it plays: the plugin glides there.
class Voicer {
    std::array<AudioProcessorParameter*,felt::SoundCount> knobs{};
public:
    explicit Voicer(AudioPluginInstance& synth) {
        std::unordered_map<std::string,AudioProcessorParameter*> by;
        for(auto* p:synth.getParameters()) by.emplace(p->getName(64).toStdString(),p);
        for(int i=0;i<felt::SoundCount;++i) if(auto f=by.find(felt::soundParams()[i].name);f!=by.end()) knobs[i]=f->second;
    }
    void set(const felt::Sound& s) {
        for(int i=0;i<felt::SoundCount;++i) if(knobs[i]) {
            const auto& p=felt::soundParams()[i];
            const float v=(s[i]-p.low)/(p.high-p.low);
            if(std::abs(knobs[i]->getValue()-v)>1e-7f) knobs[i]->setValue(v);
        }
    }
};

// Live notes sound at once. Playback arrives early and waits for its exact sample.
// The thread that reads the pipe writes orders into a ring and the audio callback carries them out. Neither waits for the other,
// and the callback takes no lock and no memory.
class Player final : public AudioIODeviceCallback {
    struct Order {enum Kind:uint8 {Now,Add,Start,Cut,Stop} kind=Now; uint8 data[3]{}; uint8 size=3; double time=0;};
    struct Event {int64 sample; uint8 data[3]; uint8 size;};
    static constexpr uint32_t Room=1<<16;
    AudioPluginInstance& synth;
    std::vector<Order> ring=std::vector<Order>(Room);
    std::atomic<uint32_t> written{0}, read{0};
    std::vector<Event> queue=std::vector<Event>(Room*4);        // in the order of their samples, from first to last
    size_t first=0, last=0;
    AudioBuffer<float> buffer;
    MidiBuffer midi;
    int64 clock=0, origin=0;
    double rate=48000;
    void give(Order order) {
        const uint32_t at=written.load(std::memory_order_relaxed);
        // Full only if no sound card has asked for anything in a long time. Then there is nobody to play it to.
        for(int wait=0;at-read.load(std::memory_order_acquire)>=Room;++wait) {if(wait>50) return; std::this_thread::sleep_for(std::chrono::milliseconds(1));}
        ring[at%Room]=order;
        written.store(at+1,std::memory_order_release);
    }
    void give(Order::Kind kind,double time,const MidiMessage* m=nullptr) {
        Order o; o.kind=kind; o.time=time;
        if(m) {if(m->getRawDataSize()>3) return; o.size=(uint8)m->getRawDataSize(); std::copy_n(m->getRawData(),o.size,o.data);}
        give(o);
    }
    void place(int64 at,const Order& o) {
        if(last==queue.size()) {
            if(!first) return;
            std::move(queue.begin()+(ptrdiff_t)first,queue.begin()+(ptrdiff_t)last,queue.begin()); last-=first; first=0;
        }
        size_t k=last++;
        for(;k>first && queue[k-1].sample>at;--k) queue[k]=queue[k-1];
        queue[k]={at,{o.data[0],o.data[1],o.data[2]},o.size};
    }
    void carryOut() {
        uint32_t at=read.load(std::memory_order_relaxed);
        const uint32_t end=written.load(std::memory_order_acquire);
        for(;at!=end;++at) {
            const Order& o=ring[at%Room];
            switch(o.kind) {
            case Order::Now: midi.addEvent(o.data,o.size,0); break;
            case Order::Add: place(origin+std::llround(o.time*rate),o); break;
            case Order::Start: first=last=0; origin=clock+int64(o.time*rate); break;
            case Order::Cut: {const int64 from=origin+std::llround(o.time*rate); while(last>first && queue[last-1].sample>=from) --last; break;}
            case Order::Stop: first=last=0; break;
            }
        }
        read.store(at,std::memory_order_release);
    }
public:
    std::atomic<float> volume{.25f};
    std::atomic<int> uiSound{-1};
    float previous=.25f;
    felt::InterfaceVoice interfaceVoice;
    AudioProcessorParameter* master=nullptr;
    explicit Player(AudioPluginInstance& s):synth(s) {
        for(auto* p:synth.getParameters()) if(p->getName(64)=="Playback gain") master=p;
    }
    void audioDeviceAboutToStart(AudioIODevice* d) override {prepare(d->getCurrentSampleRate(),d->getCurrentBufferSizeSamples());}
    void prepare(double r,int n) {                       // before the first callback, or between two devices
        rate=r;
        synth.releaseResources();
        synth.setPlayConfigDetails(0,2,rate,n);
        previous=volume.load();
        if(master) master->setValue(previous);
        synth.prepareToPlay(rate,n);
        buffer.setSize(2,n); midi.ensureSize(1<<16);
    }
    void audioDeviceStopped() override {}
    void now(const MidiMessage& m) {give(Order::Now,0,&m);}
    void start(double lead) {give(Order::Start,lead);}
    void cut(double time) {give(Order::Cut,time);}
    void add(double time,const MidiMessage& m) {give(Order::Add,time,&m);}
    void stop() {
        give(Order::Stop,0);
        for(int c=1;c<=16;++c) for(const int cc:{123,121,119}) now(MidiMessage::controllerEvent(c,cc,0));
    }
    void audioDeviceIOCallbackWithContext(const float* const*,int,float* const* out,int channels,int n,const AudioIODeviceCallbackContext&) override {
        midi.clear();
        carryOut();
        for(;first<last && queue[first].sample<clock+n;++first) midi.addEvent(queue[first].data,queue[first].size,(int)jlimit<int64>(0,n-1,queue[first].sample-clock));
        clock+=n;
        buffer.setSize(2,n,false,false,true);
        buffer.clear();
        const float target=volume.load();
        if(master && master->getValue()!=target) master->setValue(target);
        synth.processBlock(buffer,midi);
        const int ui=uiSound.exchange(-1);
        if(ui>=0) interfaceVoice.start(ui,rate);
        for(const auto metadata:midi) if(metadata.getMessage().isNoteOn()) {interfaceVoice.stop(); break;}
        // Older plugins still need their gain applied here.
        for(int i=0;i<n;++i) {
            const float gain=previous+(target-previous)*(i+1)/n;
            const float tap=interfaceVoice.next();
            for(int c=0;c<2;++c)
                buffer.setSample(c,i,jlimit(-.89f,.89f,(master ? 1.f : gain)*buffer.getSample(c,i)+gain*tap));
        }
        previous=target;
        for(int c=0;c<channels;++c) {
            if(!out[c]) continue;
            if(channels==1) {
                for(int i=0;i<n;++i) out[c][i]=.5f*(buffer.getSample(0,i)+buffer.getSample(1,i));
            }
            else if(c<2) FloatVectorOperations::copy(out[c],buffer.getReadPointer(c),n);
            else FloatVectorOperations::clear(out[c],n);
        }
    }
};

// Stands in for the sound card: takes blocks in real time and writes them to a file. For tests that nobody has to hear.
class Capture {
    std::unique_ptr<AudioFormatWriter> writer;
    std::atomic<bool> done{false};
    std::thread clock;
public:
    bool start(Player& player,const String& target) {
        const File file=File::getCurrentWorkingDirectory().getChildFile(target);
        if(file.exists() && !file.deleteFile()) return false;
        auto stream=file.createOutputStream();
        if(!stream) return false;
        WavAudioFormat format;
        writer.reset(format.createWriterFor(stream.get(),48000,2,24,{},0));
        if(!writer) return false;
        stream.release();
        player.prepare(48000,256);
        clock=std::thread([this,&player]{
            AudioBuffer<float> out(2,256);
            const auto begun=std::chrono::steady_clock::now();
            for(int64 at=0;!done;at+=256) {
                std::this_thread::sleep_until(begun+std::chrono::microseconds(at*1000000/48000));
                player.audioDeviceIOCallbackWithContext(nullptr,0,out.getArrayOfWritePointers(),2,256,{});
                writer->writeFromAudioSampleBuffer(out,0,256);
            }
        });
        return true;
    }
    ~Capture() {done=true; if(clock.joinable()) clock.join();}
};

// "seconds V 1 age=0.4 lid=0.2" in an event file changes the sound at that moment. A third file holds the sound from the start.
static int renderFile(AudioPluginInstance& synth,const String& source,const String& target,const String& sound) {
    Voicer voicer(synth);
    std::vector<std::pair<int64,felt::Sound>> sounds;
    felt::Sound first;
    if(sound.isNotEmpty()) {
        std::ifstream file(std::filesystem::path(sound.toWideCharPointer()));
        std::string text; std::getline(file,text);
        if(!first.parse(text)) return 10;
    }
    voicer.set(first);
    std::ifstream in(std::filesystem::path(source.toWideCharPointer()));
    std::string line;
    std::vector<std::pair<int64,MidiMessage>> events;
    const int rate=48000,block=256;
    while(std::getline(in,line)) {
        std::istringstream words(line);
        double time; MidiMessage m;
        if(const size_t v=line.find(" V "); v!=std::string::npos) {
            felt::Sound s;
            if(words>>time && s.parse(line.substr(v+3))) sounds.push_back({std::llround(time*rate),s});
            continue;
        }
        if(parseEvent(words,time,m)) events.push_back({std::llround(time*rate),m});
    }
    if(events.empty()) return 7;
    std::stable_sort(events.begin(),events.end(),[](const auto& a,const auto& b){return a.first < b.first;});
    synth.setPlayConfigDetails(0,2,rate,block);
    synth.prepareToPlay(rate,block);
    const File file=File::getCurrentWorkingDirectory().getChildFile(target);
    if (file.exists() && !file.deleteFile()) return 8;
    std::unique_ptr<FileOutputStream> stream(file.createOutputStream());
    if(!stream) return 8;
    WavAudioFormat format;
    std::unique_ptr<AudioFormatWriter> writer(format.createWriterFor(stream.get(),rate,2,24,{},0));
    if(!writer) return 8;
    stream.release();
    AudioBuffer<float> audio(2,block);
    MidiBuffer midi;
    size_t next=0;
    for(int64 at=0;at<events.back().first+4*rate;at+=block) {
        midi.clear(); audio.clear();
        while(!sounds.empty() && sounds.front().first<at+block) {voicer.set(sounds.front().second); sounds.erase(sounds.begin());}
        for(;next<events.size() && events[next].first<at+block;++next)
            midi.addEvent(events[next].second,(int)jmax<int64>(0,events[next].first-at));
        synth.processBlock(audio,midi);
        if (!writer->writeFromAudioSampleBuffer(audio,0,block)) return 9;
    }
    synth.releaseResources();
    return 0;
}

// How much louder than Neutral a sound is, in loudness units (ITU-R BS.1770), on a few bars of ordinary piano playing.
static double loudness(AudioPluginInstance& synth,Voicer& voicer,const felt::Sound& sound) {
    std::vector<std::pair<int64,MidiMessage>> events;
    const auto at=[&](double time,const MidiMessage& m){events.push_back({std::llround(time*48000),m});};
    static const int chords[4][3]={{48,64,67},{45,60,64},{41,57,60},{43,59,62}};
    for(int bar=0;bar<4;++bar) {
        const double t=.1+bar*1.6;
        at(t,MidiMessage::controllerEvent(1,64,0)); at(t+.12,MidiMessage::controllerEvent(1,64,bar==3 ? 0 : 127));
        const float hard=.38f+.13f*float(bar);
        for(int k=0;k<8;++k) {
            const int key=k==0 ? chords[bar][0]-12 : chords[bar][k%3]+(k>4 ? 24 : 12);
            at(t+k*.2,MidiMessage::noteOn(1,key,hard)); at(t+k*.2+.22,MidiMessage::noteOff(1,key));
            if(k%4==0) for(int n=1;n<3;++n){at(t+k*.2,MidiMessage::noteOn(1,chords[bar][n],hard*.8f)); at(t+k*.2+.5,MidiMessage::noteOff(1,chords[bar][n]));}
        }
    }
    std::stable_sort(events.begin(),events.end(),[](const auto& a,const auto& b){return a.first<b.first;});
    synth.releaseResources();
    voicer.set(sound);
    synth.setPlayConfigDetails(0,2,48000,256);
    synth.prepareToPlay(48000,256);
    AudioBuffer<float> audio(2,256); MidiBuffer midi;
    double a[2][2]={},b[2][2]={}; std::vector<double> parts; size_t next=0;
    for(int64 t=0;t<48000*7;t+=256) {
        midi.clear(); audio.clear();
        for(;next<events.size() && events[next].first<t+256;++next) midi.addEvent(events[next].second,int(events[next].first-t));
        synth.processBlock(audio,midi);
        double sum=0;
        for(int c=0;c<2;++c) for(int i=0;i<256;++i) {
            const double x=audio.getSample(c,i)+1.69065929318241*a[c][0]-.73248077421585*a[c][1];
            const double y=1.53512485958697*x-2.69169618940638*a[c][0]+1.19839281085285*a[c][1]; a[c][1]=a[c][0]; a[c][0]=x;
            const double u=y+1.99004745483398*b[c][0]-.99007225036621*b[c][1];
            const double z=u-2*b[c][0]+b[c][1]; b[c][1]=b[c][0]; b[c][0]=u;
            sum+=z*z;
        }
        parts.push_back(sum/256);
    }
    double mean=0; for(double p:parts) mean+=p/parts.size();
    double loud=0; int n=0;
    for(double p:parts) if(p>mean*.1){loud+=p;++n;}
    return 10*std::log10(loud/std::max(1,n)+1e-15);
}

int main(int argc,char** argv) {
    ScopedJuceInitialiser_GUI init;
    auto folder=File::getSpecialLocation(File::currentExecutableFile).getParentDirectory();
    auto log=folder.getChildFile("PianoHost.log");
    log.replaceWithText("Loading Felt VST3\n");
    VST3PluginFormat format;
    OwnedArray<PluginDescription> types;
    format.findAllTypesForFile(types,folder.getChildFile("Felt.vst3").getFullPathName());
    if(types.isEmpty()){log.appendText("Plugin unavailable\n");return 2;}
    String error;
    auto synth=format.createInstanceFromDescription(*types[0],48000,256,error);
    if(!synth){log.appendText(error);return 3;}
    const String mode=argc>1 ? argv[1] : "";
    if(mode=="--render") return argc>3 ? renderFile(*synth,argv[2],argv[3],argc>4 ? argv[4] : "") : 1;
    if(mode=="--weigh") {
        // A hand never strikes twice alike. A fresh instrument for each sound varies every note in the same way.
        const auto weigh=[&](const felt::Sound& sound) {
            auto one=format.createInstanceFromDescription(*types[0],48000,256,error);
            if(!one) return 0.;
            Voicer voicer(*one);
            return loudness(*one,voicer,sound);
        };
        const double usual=weigh({});
        for(int i=2;i<argc;++i) {
            felt::Sound s;
            if(!s.parse(argv[i])) return 1;
            s[felt::Trim]=0;
            std::cout<<weigh(s)-usual<<std::endl;
        }
        return 0;
    }
    if(mode=="--check"){
        synth->setPlayConfigDetails(0,2,48000,256);
        synth->prepareToPlay(48000,256);
        AudioBuffer<float> buf(2,256);
        MidiBuffer midi;
        // The dampers have to stop a note, and the pedal has to hold one.
        auto play=[&](bool pedal){
            float peak=0;
            for(int i=0;i<800;++i){
                buf.clear(); midi.clear();
                if(i==0)midi.addEvent(MidiMessage::controllerEvent(1,64,pedal?127:0),0);
                if(i==1)midi.addEvent(MidiMessage::noteOn(1,60,.75f),0);
                if(i==20)midi.addEvent(MidiMessage::noteOff(1,60),0);
                synth->processBlock(buf,midi);
                peak=std::max(peak,buf.getMagnitude(0,256));
            }
            return std::make_pair(peak,buf.getMagnitude(0,256));
        };
        auto dry=play(false),held=play(true);
        std::cout<<"Peak "<<dry.first<<" tail "<<dry.second<<" pedalled "<<held.second<<std::endl;
        synth->releaseResources();
        return dry.first>.01f && dry.second<.001f && held.second>dry.second*4 ? 0:4;
    }
    Player player(*synth);
    Voicer voicer(*synth);
    AudioDeviceManager devices;
    Capture capture;
    if(mode=="--capture"){
        if(argc<3 || !capture.start(player,argv[2]))return 8;
        log.appendText("Ready: writing to a file\n");
    }
    else{
        error=devices.initialise(0,2,nullptr,true);
        if(error.isNotEmpty()){log.appendText(error);return 5;}
        auto setup=devices.getAudioDeviceSetup();
        if(auto* audio=devices.getCurrentAudioDevice()){
            // Prefer a short live buffer. Keep a smaller device default and
            // retain the working setup if the endpoint rejects the change.
            const auto sizes=audio->getAvailableBufferSizes();
            for(int frames : {128, 192, 256}) {
                if(setup.bufferSize>0 && setup.bufferSize<=frames) break;
                if(!sizes.contains(frames)) continue;
                auto candidate=setup;
                candidate.bufferSize=frames;
                if(devices.setAudioDeviceSetup(candidate,false).isEmpty()) break;
                devices.setAudioDeviceSetup(setup,false);
            }
        }
        auto* device=devices.getCurrentAudioDevice();
        if(!device)return 6;
        devices.addAudioCallback(&player);
        log.appendText("Ready: "+device->getName()+" buffer "+String(device->getCurrentBufferSizeSamples())+"\n");
    }
    auto* loop=MessageManager::getInstance();
    // One command per line:
    //   60 100        live note and velocity, 0 to release. -1 0 quits
    //   C 64 127      live controller
    //   S 0.35        playback time zero is this many seconds from now
    //   E 1.5 144 60 80   playback event: seconds, MIDI status, two data bytes
    //   K 2.75        forget the playback events from this time on. What sounds goes on
    //   X             stop playback
    //   V 1 age=0.4   how the piano sounds (Sound.h). What is not named is Neutral. Notes and timing are untouched
    std::thread input([&]{
        std::string line;
        while(std::getline(std::cin,line)){
            std::istringstream words(line);
            const int first=words.peek();
            if(line=="click"){player.uiSound=1;continue;}
            if(first=='U'){words.get();int kind;if(words>>kind && kind>=0 && kind<=6) player.uiSound=kind;continue;}
            if(first=='M'){
                words.get();
                float gain;
                if(words>>gain && std::isfinite(gain)) player.volume=jlimit(0.f,1.f,gain);
                continue;
            }
            if(first=='V') {
                felt::Sound s;
                if(s.parse(line.substr(1))) voicer.set(s);
                continue;
            }
            if(first=='E' || first=='S' || first=='C' || first=='K' || first=='X'){
                words.get();
                double time=0; int a,b; MidiMessage m;
                if(first=='E'){if(parseEvent(words,time,m))player.add(time,m);}
                else if(first=='S'){words>>time;player.start(jlimit(0.,10.,time));}
                else if(first=='K'){if(words>>time)player.cut(time);}
                else if(first=='X')player.stop();
                else if(words>>a>>b && a>=0 && a<120 && b>=0 && b<128)player.now(MidiMessage::controllerEvent(1,a,b));
                continue;
            }
            int key,vel;
            if(!(words>>key>>vel))continue;
            if(key<0)break;
            if(key>127 || vel<0 || vel>127)continue;
            player.now(vel ? MidiMessage::noteOn(1,key,(uint8)vel) : MidiMessage::noteOff(1,key));
        }
        loop->stopDispatchLoop();
    });
    loop->runDispatchLoop();
    input.join();
    devices.removeAudioCallback(&player);
    synth->releaseResources();
    return 0;
}
