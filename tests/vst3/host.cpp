#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstevents.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <dlfcn.h>
#include <iostream>
#include <limits>
#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#endif

using namespace Steinberg;
using namespace Steinberg::Vst;
#define CHECK(x) do { if (!(x)) { std::cerr << "Failed line " << __LINE__ << '\n'; return 1; } } while(false)

struct Events final : IEventList {
    int32 count=2;
    int32 end=220;
    bool dense=false, mixed=false, badTail=false, cancel=false;
    int32 offset=0, first=0, total=0;
    tresult queryInterface(const TUID,void**) override { return kNoInterface; }
    uint32 addRef() override { return 1; }
    uint32 release() override { return 1; }
    int32 getEventCount() override { return count; }
    tresult addEvent(Event&) override { return kNotImplemented; }
    tresult getEvent(int32 i,Event& e) override {
        e={};
        if (dense) {
            i+=first;
            const bool last=i==total-1;
            const int32 frame=i==0 ? 23 : last ? end : 128;
            e.sampleOffset=frame-offset;
            if (last || i==total-2) {
                e.type=Event::kNoteOffEvent;
                e.noteOff.noteId=last ? 34 : cancel ? 77 : 99;
                e.noteOff.pitch=69;
                if (badTail && last) e.sampleOffset=5;
            } else if (mixed && i>0 && i<total-3 && (i%2)) {
                e.type=Event::kPolyPressureEvent;
            } else {
                e.type=Event::kNoteOnEvent;
                e.noteOn.noteId=cancel && i==total-3 ? 77 : (i==total-3 || !i ? 34 : 99);
                e.noteOn.pitch=69;
                e.noteOn.velocity=i==total-3 || !i ? 1 : 0.25f;
            }
            return kResultOk;
        }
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
int play(IComponent& c, IAudioProcessor& p, int rate, bool paired) {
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
    if (paired) {
        // Four more identical notes visit B, A, B and A across wrap.
        for (int sign : {-1,1,-1,1}) {
            CHECK(p.process(data)==kResultOk && out.silenceFlags==0 && l==r);
            CHECK(l[22]==0 && l[23]==sign*0.0625 && l[26]==-sign*0.0625 && l[220]==0);
        }
        CHECK(p.setProcessing(false)==kResultOk && p.setProcessing(true)==kResultOk);
        CHECK(p.process(data)==kResultOk && l[23]==0.0625 && l==r);
        CHECK(p.setProcessing(false)==kResultOk && c.setActive(false)==kResultOk);
        std::cout << rate << " Hz / " << sizeof(Sample)*8 << " bit A/B passed\n";
        return 0;
    }
    const auto firstSample=l[23];
    for (int count : {256,257,4096,4097,16384}) {
        Events batch;
        batch.dense=true;
        batch.mixed=count>=4096;
        batch.count=batch.total=count;
        data.inputEvents=&batch;
        CHECK(p.process(data)==kResultOk && out.silenceFlags==0 && l==r);
        CHECK(l[23]==firstSample && l[128]==firstSample);
        CHECK(std::all_of(l.begin()+220,l.end(),[](Sample x) { return x==0; }));
        const auto whole=l;
        // Repeat as two host blocks, splitting just before the retrigger.
        data.numSamples=128;
        batch.count=1;
        CHECK(p.process(data)==kResultOk && l==r && std::equal(l.begin(),l.begin()+128,whole.begin()));
        batch.count=count-1;
        batch.first=1;
        batch.offset=128;
        CHECK(p.process(data)==kResultOk && l==r && std::equal(l.begin(),l.begin()+128,whole.begin()+128));
        data.numSamples=256;
        batch.first=batch.offset=0;
        batch.count=count;
        // Starting and stopping ID 77 on one frame must silence ID 34 too.
        batch.cancel=true;
        CHECK(p.process(data)==kResultOk && out.silenceFlags==0 && l==r && l[23]==firstSample);
        CHECK(std::all_of(l.begin()+128,l.end(),[](Sample x) { return x==0; }));
        batch.badTail=true;
        CHECK(p.process(data)!=kResultOk && out.silenceFlags==3 && l==r);
        CHECK(std::all_of(l.begin(),l.end(),[](Sample x) { return x==0; }));
    }
    notes.count=16385;
    data.inputEvents=&notes;
    l.fill(1);
    CHECK(p.process(data)!=kResultOk && out.silenceFlags==3 && l==r && l[0]==0);
    notes.count=2;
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
    const bool paired=argc==3 && !std::strcmp(argv[2],"--paired");
    CHECK(argc==2 || paired || (argc==3 && !std::strcmp(argv[2],"--reject")));
    constexpr auto expectedName="R-D50 Checkpoint";
#else
    constexpr bool paired=false;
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
    if (argc==3 && !paired) {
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
    CHECK(!edit->createView("unknown"));
#ifdef __APPLE__
    auto* view=edit->createView(ViewType::kEditor);
    CHECK(view && view->canResize()==kResultTrue);
    CHECK(view->isPlatformTypeSupported(kPlatformTypeNSView)==kResultTrue);
    ViewRect rect;
    CHECK(view->getSize(&rect)==kResultOk && rect.getWidth()==1024);
    for (int w : {640,1280,1920,3840}) {
        rect.right=w;
        CHECK(view->checkSizeConstraint(&rect)==kResultOk && rect.getHeight()==w*3/8);
        CHECK(view->onSize(&rect)==kResultOk);
    }
    constexpr auto hi=std::numeric_limits<int32>::max();
    ViewRect overflow(std::numeric_limits<int32>::min(),0,hi,50);
    CHECK(view->onSize(&overflow)==kInvalidArgument);
    ViewRect corner(hi-1,0,hi,20);
    CHECK(view->checkSizeConstraint(&corner)==kInvalidArgument && corner.bottom==20);
    CHECK(view->getSize(&rect)==kResultOk && rect.getWidth()==3840 && rect.getHeight()==1440);
    CHECK(view->release()==0);
#endif
    edit->release();
    CHECK(c->queryInterface(IAudioProcessor_iid,&obj)==kResultOk);
    auto* p=static_cast<IAudioProcessor*>(obj);
    SpeakerArrangement arr=SpeakerArr::kMono;
    CHECK(p->setBusArrangements(nullptr,0,&arr,1)==kResultFalse);
    arr=SpeakerArr::kStereo;
    CHECK(p->setBusArrangements(nullptr,0,&arr,1)==kResultOk);
    for (int hz : {44100,48000,96000}) {
        CHECK(play<float>(*c,*p,hz,paired)==0);
        CHECK(play<double>(*c,*p,hz,paired)==0);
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
