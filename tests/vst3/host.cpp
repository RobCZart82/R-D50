#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstevents.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <dlfcn.h>
#include <iostream>
#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#endif

using namespace Steinberg;
using namespace Steinberg::Vst;
#define CHECK(x) do { if (!(x)) { std::cerr << "Failed line " << __LINE__ << '\n'; return 1; } } while(false)

struct Events final : IEventList {
    int32 count=2;
    int32 end=220;
    tresult queryInterface(const TUID,void**) override { return kNoInterface; }
    uint32 addRef() override { return 1; }
    uint32 release() override { return 1; }
    int32 getEventCount() override { return count; }
    tresult addEvent(Event&) override { return kNotImplemented; }
    tresult getEvent(int32 i,Event& e) override {
        e={};
        if (!i) {
            e.type=Event::kNoteOnEvent;
            e.noteOn.noteId=34;
            e.noteOn.pitch=69;
            e.noteOn.velocity=1;
            e.sampleOffset=23;
        } else {
            e.type=Event::kNoteOffEvent;
            e.noteOff.noteId=34;
            e.noteOff.pitch=69;
            e.sampleOffset=end;
        }
        return kResultOk;
    }
};

template<class Sample>
int play(IComponent& c, IAudioProcessor& p, int rate) {
    constexpr auto size=sizeof(Sample)==4 ? kSample32 : kSample64;
    ProcessSetup setup{kRealtime,size,256,double(rate)};
    CHECK(p.setupProcessing(setup)==kResultOk);
    CHECK(c.setActive(true)==kResultOk && p.setProcessing(true)==kResultOk);
    ProcessData data;
    data.symbolicSampleSize=size;
    CHECK(p.process(data)==kResultOk);
    std::array<Sample,256> l{},r{};
    Sample* planes[]={l.data(),r.data()};
    AudioBusBuffers out;
    out.numChannels=2;
    if constexpr (sizeof(Sample)==4) out.channelBuffers32=planes;
    else out.channelBuffers64=planes;
    data.numOutputs=1;
    data.outputs=&out;
    data.numSamples=256;
    l.fill(1);
    CHECK(p.process(data)==kResultOk && out.silenceFlags==3 && l==r && l[0]==0);
    Events notes;
    data.inputEvents=&notes;
    CHECK(p.process(data)==kResultOk && out.silenceFlags==0 && l==r);
    for (int i=0; i<256; ++i) {
        CHECK(std::isfinite(l[i]) && std::abs(l[i])<=0.0625);
        if (i<23 || i>=220) CHECK(l[i]==0);
    }
#ifdef RD50_CHECKPOINT
    CHECK(l[23]==0.0625 && l[26]==-0.0625);
#else
    const int peak=23+int(std::round(rate/1760.0));
    CHECK(l[23]>0 && l[peak]>0.06);
#endif
    data.inputEvents=nullptr;
    CHECK(p.process(data)==kResultOk && out.silenceFlags==3);
    data.inputEvents=&notes;
    notes.end=3;
    l.fill(1);
    CHECK(p.process(data)!=kResultOk && out.silenceFlags==3 && l[0]==0);
    notes.count=1;
    CHECK(p.process(data)==kResultOk && out.silenceFlags==0);
    CHECK(p.setProcessing(false)==kResultOk && p.setProcessing(true)==kResultOk);
    data.inputEvents=nullptr;
    CHECK(p.process(data)==kResultOk && out.silenceFlags==3);
    CHECK(p.setProcessing(false)==kResultOk && c.setActive(false)==kResultOk);
    std::cout << rate << " Hz / " << sizeof(Sample)*8 << " bit passed\n";
    return 0;
}

int main(int argc,char** argv) {
#ifdef RD50_CHECKPOINT
    CHECK(argc==2 || (argc==3 && !std::strcmp(argv[2],"--reject")));
    constexpr auto expectedName="R-D50 Checkpoint";
#else
    CHECK(argc==2);
    constexpr auto expectedName="R-D50 Diagnostic";
#endif
#ifdef __APPLE__
    // Load through the bundle metadata, just as a macOS host would.
    auto url=CFURLCreateFromFileSystemRepresentation(nullptr,
        reinterpret_cast<const UInt8*>(argv[1]),std::strlen(argv[1]),true);
    CHECK(url);
    auto bundle=CFBundleCreate(nullptr,url);
    CFRelease(url);
    CHECK(bundle);
    auto identifier=CFBundleGetIdentifier(bundle);
#ifdef RD50_CHECKPOINT
    CHECK(identifier && CFEqual(identifier,CFSTR("org.rd50.checkpoint.vst3")));
#else
    CHECK(identifier && CFEqual(identifier,CFSTR("org.rd50.diagnostic.vst3")));
#endif
    CHECK(CFBundleLoadExecutable(bundle));
    auto enter=reinterpret_cast<bool(*)(CFBundleRef)>(
        CFBundleGetFunctionPointerForName(bundle,CFSTR("bundleEntry")));
    auto leave=reinterpret_cast<bool(*)()>(
        CFBundleGetFunctionPointerForName(bundle,CFSTR("bundleExit")));
    auto get=reinterpret_cast<IPluginFactory*(*)()>(
        CFBundleGetFunctionPointerForName(bundle,CFSTR("GetPluginFactory")));
    CHECK(enter && enter(bundle));
#else
    void* lib=dlopen(argv[1],RTLD_NOW|RTLD_LOCAL);
    if (!lib) { std::cerr << dlerror() << '\n'; return 1; }
    auto enter=reinterpret_cast<bool(*)(void*)>(dlsym(lib,"ModuleEntry"));
    auto leave=reinterpret_cast<bool(*)()>(dlsym(lib,"ModuleExit"));
    auto get=reinterpret_cast<IPluginFactory*(*)()>(dlsym(lib,"GetPluginFactory"));
    CHECK(enter && enter(lib));
#endif
    CHECK(get && leave);
    auto* f=get();
    CHECK(f && f->countClasses()==1);
    void* obj=nullptr;
    CHECK(f->queryInterface(IPluginFactory2_iid,&obj)==kResultOk);
    auto* f2=static_cast<IPluginFactory2*>(obj);
    PClassInfo2 info;
    CHECK(f2->getClassInfo2(0,&info)==kResultOk && !std::strcmp(info.name,expectedName));
    CHECK(!std::strcmp(info.subCategories,PlugType::kInstrumentSynth));
    CHECK(f2->getClassInfo2(1,&info)!=kResultOk);
    f2->release();
    CHECK(f->createInstance(info.cid,IComponent_iid,&obj)==kResultOk && obj);
    auto* c=static_cast<IComponent*>(obj);
#ifdef RD50_CHECKPOINT
    if (argc==3) {
        CHECK(c->initialize(nullptr)==kResultFalse);
        CHECK(c->release()==0);
        f->release();
        CHECK(leave());
#ifdef __APPLE__
        CFBundleUnloadExecutable(bundle);
        CFRelease(bundle);
#else
        CHECK(dlclose(lib)==0);
#endif
        return 0;
    }
#endif
    CHECK(c->initialize(nullptr)==kResultOk);
    CHECK(c->getBusCount(kAudio,kInput)==0 && c->getBusCount(kEvent,kInput)==1);
    BusInfo bus;
    CHECK(c->getBusInfo(kAudio,kOutput,0,bus)==kResultOk && bus.channelCount==2);
    CHECK(c->queryInterface(IEditController_iid,&obj)==kResultOk);
    auto* edit=static_cast<IEditController*>(obj);
    CHECK(edit->getParameterCount()==0);
    edit->release();
    CHECK(c->queryInterface(IAudioProcessor_iid,&obj)==kResultOk);
    auto* p=static_cast<IAudioProcessor*>(obj);
    SpeakerArrangement arr=SpeakerArr::kMono;
    CHECK(p->setBusArrangements(nullptr,0,&arr,1)==kResultFalse);
    arr=SpeakerArr::kStereo;
    CHECK(p->setBusArrangements(nullptr,0,&arr,1)==kResultOk);
    for (int hz : {44100,48000,96000}) {
        CHECK(play<float>(*c,*p,hz)==0);
        CHECK(play<double>(*c,*p,hz)==0);
    }
    p->release();
    CHECK(c->terminate()==kResultOk && c->release()==0);
    f->release();
    CHECK(leave());
#ifdef __APPLE__
    CFBundleUnloadExecutable(bundle);
    CFRelease(bundle);
#else
    CHECK(dlclose(lib)==0);
#endif
}
