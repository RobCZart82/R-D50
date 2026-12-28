#ifdef RD50_CHECKPOINT
#include "checkpoint.hpp"
#include <cstdlib>
#include <fstream>
#include <string>
#else
#include "diagnostic.hpp"
#endif
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include <atomic>
#include <cstring>
#include <new>
#include <optional>
#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#include "panel.hpp"
#include <memory>
namespace rdpanel { Steinberg::IPlugView* makeView(std::shared_ptr<State>); }
#endif

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace {
#ifdef RD50_CHECKPOINT
using Synth=d50::experimental::CheckpointInstrument;
constexpr TUID cid=INLINE_UID(0x9CC8AA28,0x24B04736,0x8B7012D2,0xA688CC75);
constexpr auto name="R-D50 Checkpoint";
#else
using Synth=d50::diagnostic::Instrument;
constexpr TUID cid=INLINE_UID(0x331A5E7C,0xBED34CE4,0xB20A8306,0x7B3D2552);
constexpr auto name="R-D50 Diagnostic";
#endif
constexpr auto vendor="R-D50 Project";
bool same(const char* a, const char* b) { return a && b && !std::memcmp(a,b,sizeof(TUID)); }

// Single-component instrument. No persistent note state.
class Plugin final : public IComponent, public IAudioProcessor, public IEditController,
                     public IProcessContextRequirements {
    std::atomic<uint32> refs{1};
    Synth synth;
#ifdef __APPLE__
    std::shared_ptr<rdpanel::State> panel=std::make_shared<rdpanel::State>();
#endif
    void resetVoice() {
        synth.reset();
#ifdef __APPLE__
        panel->note.store(0,std::memory_order_relaxed);
#endif
    }
    using Note=d50::diagnostic::Note;
    static constexpr int32 maxHostEvents=16384;
    bool initialized=false, active=false, playing=false, output=true, events=true;
    int32 format=kSample32, maximum=0;

    template<class Sample>
    tresult render(ProcessData& data, Sample** channels) {
        if (!channels || !channels[0] || !channels[1]) return kInvalidArgument;
        auto& flags=data.outputs[0].silenceFlags;
        auto mute=[&] {
            resetVoice();
            for (int i=0; i<2; ++i) std::fill_n(channels[i],data.numSamples,Sample{});
            flags=3;
        };
        if (!playing) { mute(); return kResultOk; }
        auto* list=events ? data.inputEvents : nullptr;
        const int32 count=list ? list->getEventCount() : 0;
        if (count<0 || count>maxHostEvents) { mute(); return kResultFalse; }
        // Both instruments are monophonic with immediate stops. Only the
        // final state at each frame can affect samples. Preserve retriggers.
        int frame=0;
        std::optional<Note> action;
        auto renderUntil=[&](int end) {
            if (!synth.process(channels[0]+frame,channels[1]+frame,end-frame,
                               action ? &*action : nullptr,action ? 1 : 0)) return false;
            action.reset();
            frame=end;
            return true;
        };
        for (int32 i=0; i<count; ++i) {
            Event e{};
            if (list->getEvent(i,e)!=kResultOk) { mute(); return kResultFalse; }
            if (e.busIndex!=0 || (e.type!=Event::kNoteOnEvent && e.type!=Event::kNoteOffEvent))
                continue;
            Note n=e.type==Event::kNoteOnEvent
                ? Note{e.sampleOffset,e.noteOn.channel,e.noteOn.pitch,e.noteOn.noteId,e.noteOn.velocity}
                : Note{e.sampleOffset,e.noteOff.channel,e.noteOff.pitch,e.noteOff.noteId,0};
            if (!d50::diagnostic::validNotes(&n,1,data.numSamples) || n.frame<frame ||
                (n.frame>frame && !renderUntil(n.frame))) {
                mute();
                return kResultFalse;
            }
            n.frame=0;
            if (n.velocity>0) action=n;
            else {
                const auto held=action ? action : synth.activeNote();
                if (held && held->velocity>0 && held->matches(n)) {
                    // A same-frame start and stop also cuts off any older voice.
                    action=synth.activeNote();
                    if (action) {
                        action->frame=0;
                        action->velocity=0;
                    }
                }
            }
        }
        if (!renderUntil(data.numSamples)) {
            mute();
            return kResultFalse;
        }
#ifdef __APPLE__
        const auto n=synth.activeNote();
        panel->note.store(n ? (n->pitch<<8) | std::max(1,int(n->velocity*127+.5f)) : 0,
                          std::memory_order_relaxed);
        panel->apply(channels,data.numSamples);
#endif
        flags=0;
        for (int i=0; i<2; ++i)
            if (std::all_of(channels[i],channels[i]+data.numSamples,[](Sample x) { return x==0; }))
                flags|=1u<<i;
        return kResultOk;
    }

public:
    tresult queryInterface(const TUID id,void** out) override {
        if (!out) return kInvalidArgument;
        *out=nullptr;
        if (same(id,FUnknown_iid) || same(id,IPluginBase_iid) || same(id,IComponent_iid))
            *out=static_cast<IComponent*>(this);
        else if (same(id,IAudioProcessor_iid)) *out=static_cast<IAudioProcessor*>(this);
        else if (same(id,IEditController_iid)) *out=static_cast<IEditController*>(this);
        else if (same(id,IProcessContextRequirements_iid))
            *out=static_cast<IProcessContextRequirements*>(this);
        else return kNoInterface;
        addRef();
        return kResultOk;
    }
    uint32 addRef() override { return ++refs; }
    uint32 release() override {
        const auto n=--refs;
        if (!n) delete this;
        return n;
    }
    tresult initialize(FUnknown*) override {
        if (initialized) return kResultFalse;
#ifdef RD50_CHECKPOINT
        try {
            const char* home=std::getenv("HOME");
            if (!home || home[0]!='/') return kResultFalse;
            std::ifstream input(std::string(home)+"/Library/Application Support/R-D50/checkpoint.bin",
                                std::ios::binary);
            if (!input || !synth.load(input)) return kResultFalse;
        } catch (...) {
            return kResultFalse;
        }
#endif
        initialized=output=events=true;
        return kResultOk;
    }
    tresult terminate() override {
        resetVoice();
        initialized=active=playing=false;
        maximum=0;
        return kResultOk;
    }
    tresult getControllerClassId(TUID) override { return kNotImplemented; }
    tresult setIoMode(IoMode) override { return kNotImplemented; }
    int32 getBusCount(MediaType t,BusDirection d) override {
        return (t==kAudio && d==kOutput) || (t==kEvent && d==kInput);
    }
    tresult getBusInfo(MediaType t,BusDirection d,int32 i,BusInfo& info) override {
        if (i || !getBusCount(t,d)) return kInvalidArgument;
        info={};
        info.mediaType=t;
        info.direction=d;
        info.channelCount=t==kAudio ? 2 : 16;
        info.busType=kMain;
        info.flags=BusInfo::kDefaultActive;
        if (t==kAudio) std::copy_n(u"Stereo",7,info.name);
        else std::copy_n(u"Notes",6,info.name);
        return kResultOk;
    }
    tresult getRoutingInfo(RoutingInfo&,RoutingInfo&) override { return kNotImplemented; }
    tresult activateBus(MediaType t,BusDirection d,int32 i,TBool state) override {
        if (i || !getBusCount(t,d)) return kInvalidArgument;
        (t==kAudio ? output : events)=state;
        if (!state) resetVoice();
        return kResultOk;
    }
    tresult setActive(TBool state) override {
        if (state && (!initialized || !maximum)) return kResultFalse;
        if (active!=bool(state)) { playing=false; resetVoice(); }
        active=state;
        return kResultOk;
    }
    tresult setState(IBStream*) override { return kResultOk; }
    tresult getState(IBStream*) override { return kResultOk; }

    tresult setBusArrangements(SpeakerArrangement*,int32 ni,SpeakerArrangement* out,int32 no) override {
        return !ni && no==1 && out && *out==SpeakerArr::kStereo ? kResultOk : kResultFalse;
    }
    tresult getBusArrangement(BusDirection d,int32 i,SpeakerArrangement& arr) override {
        if (i || d!=kOutput) return kInvalidArgument;
        arr=SpeakerArr::kStereo;
        return kResultOk;
    }
    tresult canProcessSampleSize(int32 size) override {
        return size==kSample32 || size==kSample64 ? kResultOk : kResultFalse;
    }
    uint32 getProcessContextRequirements() override { return 0; }
    uint32 getLatencySamples() override { return 0; }
    uint32 getTailSamples() override { return kNoTail; }
    tresult setupProcessing(ProcessSetup& s) override {
        if (!initialized || active || s.maxSamplesPerBlock<=0 ||
            canProcessSampleSize(s.symbolicSampleSize)!=kResultOk) return kResultFalse;
        maximum=0;
        if (!synth.prepare(s.sampleRate)) return kResultFalse;
        format=s.symbolicSampleSize;
        maximum=s.maxSamplesPerBlock;
        return kResultOk;
    }
    tresult setProcessing(TBool state) override {
        if (state && !active) return kResultFalse;
        if (!state) resetVoice();
        playing=state;
        return kResultOk;
    }
    tresult process(ProcessData& data) override {
        if (!active || data.numSamples<0 || data.numSamples>maximum) return kInvalidArgument;
        if (!data.numSamples || !output || !data.numOutputs) return kResultOk;
        if (data.symbolicSampleSize!=format || data.numOutputs!=1 || !data.outputs ||
            data.outputs[0].numChannels!=2) return kInvalidArgument;
        return format==kSample32 ? render(data,data.outputs[0].channelBuffers32)
                                 : render(data,data.outputs[0].channelBuffers64);
    }

    tresult setComponentState(IBStream*) override { return kResultOk; }
    int32 getParameterCount() override { return 0; }
    tresult getParameterInfo(int32,ParameterInfo&) override { return kInvalidArgument; }
    tresult getParamStringByValue(ParamID,ParamValue,String128) override { return kResultFalse; }
    tresult getParamValueByString(ParamID,TChar*,ParamValue&) override { return kResultFalse; }
    ParamValue normalizedParamToPlain(ParamID,ParamValue) override { return 0; }
    ParamValue plainParamToNormalized(ParamID,ParamValue) override { return 0; }
    ParamValue getParamNormalized(ParamID) override { return 0; }
    tresult setParamNormalized(ParamID,ParamValue) override { return kResultFalse; }
    tresult setComponentHandler(IComponentHandler*) override { return kResultOk; }
    IPlugView* createView(FIDString type) override {
#ifdef __APPLE__
        if (type && !std::strcmp(type,ViewType::kEditor)) return rdpanel::makeView(panel);
#else
        (void)type;
#endif
        return nullptr;
    }
};

class Factory final : public IPluginFactory2 {
    std::atomic<uint32> refs{1};
public:
    tresult queryInterface(const TUID id,void** out) override {
        if (!out) return kInvalidArgument;
        *out=nullptr;
        if (!same(id,FUnknown_iid) && !same(id,IPluginFactory_iid) && !same(id,IPluginFactory2_iid))
            return kNoInterface;
        *out=static_cast<IPluginFactory2*>(this);
        addRef();
        return kResultOk;
    }
    uint32 addRef() override { return ++refs; }
    uint32 release() override { return --refs; } // module owns the initial reference
    tresult getFactoryInfo(PFactoryInfo* info) override {
        if (!info) return kInvalidArgument;
        *info=PFactoryInfo(vendor,"https://github.com/RobCZart82/R-D50","",0);
        return kResultOk;
    }
    int32 countClasses() override { return 1; }
    tresult getClassInfo(int32 i,PClassInfo* info) override {
        if (i || !info) return kInvalidArgument;
        *info=PClassInfo(cid,PClassInfo::kManyInstances,kVstAudioEffectClass,name);
        return kResultOk;
    }
    tresult getClassInfo2(int32 i,PClassInfo2* info) override {
        if (i || !info) return kInvalidArgument;
        *info=PClassInfo2(cid,PClassInfo::kManyInstances,kVstAudioEffectClass,name,0,
                          PlugType::kInstrumentSynth,vendor,"0.5.0",kVstVersionString);
        return kResultOk;
    }
    tresult createInstance(FIDString id,FIDString iid,void** out) override {
        if (!out) return kInvalidArgument;
        *out=nullptr;
        if (!same(id,cid)) return kNoInterface;
        Plugin* instance=nullptr;
        try { instance=new(std::nothrow) Plugin; }
        catch (const std::bad_alloc&) { return kOutOfMemory; }
        if (!instance) return kOutOfMemory;
        auto result=instance->queryInterface(iid,out);
        instance->release();
        return result;
    }
};
}

extern "C" SMTG_EXPORT_SYMBOL IPluginFactory* GetPluginFactory() {
    static Factory factory;
    factory.addRef();
    return &factory;
}
#ifdef __APPLE__
extern "C" SMTG_EXPORT_SYMBOL bool bundleEntry(CFBundleRef) { return true; }
extern "C" SMTG_EXPORT_SYMBOL bool bundleExit() { return true; }
#else
extern "C" SMTG_EXPORT_SYMBOL bool ModuleEntry(void*) { return true; }
extern "C" SMTG_EXPORT_SYMBOL bool ModuleExit() { return true; }
#endif
