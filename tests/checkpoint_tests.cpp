#include "../source/plugin/checkpoint.hpp"
#include <iostream>
#include <sstream>

#define CHECK(x) do { if (!(x)) { std::cerr << "Failed line " << __LINE__ << '\n'; return 1; } } while(false)

using namespace d50;
using namespace d50::experimental;
using diagnostic::Note;

static std::string fixture() {
    // Use the last two words and require an actual AE92 store.
    std::string data="RD50PCM1";
    const Byte config[]={1,254,255,3,2,0,0};
    data.append(reinterpret_cast<const char*>(config),sizeof config);
    const auto start=data.size();
    data.resize(start+8192+65536+524288);
    data[start+1]=1;
    const Byte init[]={9,0xf0,0xbf,0xf9,9,0xf1,0,0xf8,
        9,0xf1,0,0xf8,9,0xf1,1,0xf8,9,0xf1,2,0xf8,9,0xf1,3,0xf8,9,0xf1,4,0xf8,
        9,0xf0,0xbf,0xf9,0x2c,0x38,0xae};
    const Byte poll[]={9,0xf0,0xbf,0xf9,3,0xb9,0xf9,9,0xf1,0,0xf8,0x2c,0x92,0xae};
    const Byte store[]={9,0xf1,0,0xf8};
    data.replace(start+256,sizeof init,reinterpret_cast<const char*>(init),sizeof init);
    data.replace(start+8192+0xae38,sizeof poll,reinterpret_cast<const char*>(poll),sizeof poll);
    data.replace(start+8192+0xae92,sizeof store,reinterpret_cast<const char*>(store),sizeof store);
    data.replace(data.size()-4,4,"\x7f\xff\xff\xff",4);
    return data;
}

int main() {
    static CheckpointInstrument synth;
    auto load=[&](const std::string& bytes) {
        std::istringstream input(bytes);
        return synth.load(input);
    };
    const auto data=fixture();
    // Preserve the work RAM, CPU and session at the first accepted write.
    // The following branch back to the same site gets no extra permission.
    auto loop=data;
    constexpr auto base=15+8192;
    const Byte tail[]={0xb9,0x71,9,0xf1,0x12,0xc0,0x2c,0x92,0xae};
    loop.replace(base+0xae96,sizeof tail,reinterpret_cast<const char*>(tail),sizeof tail);
    std::istringstream input(loop);
    CheckpointExecution execution;
    CHECK(!execution.step() && !execution.cpu());
    CHECK(execution.load(input) && execution.cpu()->pc==0xae96);
    CHECK(execution.steps()==14 && execution.writes()==1);
    CHECK(execution.step()->status==Status::ran && execution.cpu()->pc==0xae98);
    CHECK(execution.step()->status==Status::ran && execution.bus()->work[0x12]==0x71);
    CHECK(execution.step()->status==Status::ran && execution.cpu()->pc==0xae92);
    CHECK(execution.step()->status==Status::unmapped);
    CHECK(execution.cpu()->unmappedData==0xf800 && execution.cpu()->attemptedWrite==0x71);
    CHECK(!execution.step() && execution.steps()==17 && execution.writes()==1);
    std::istringstream truncated(loop.substr(0,100));
    CHECK(!execution.load(truncated) && !execution.cpu() && !execution.bus());
    CHECK(!execution.step() && execution.steps()==0 && execution.writes()==0);
    std::istringstream again(loop);
    CHECK(execution.load(again) && execution.bus()->work[0x12]==0);
    CHECK(execution.cpu()->pc==0xae96 && execution.steps()==14);
    auto unreachable=loop;
    unreachable[8]=2;
    unreachable.replace(base+0xae96,3,"\x2c\x96\xae",3);
    std::istringstream endless(unreachable);
    CHECK(!execution.load(endless) && !execution.step() && !execution.bus());

    // The opt-in format freezes boot. Only playback may request it.
    auto gated=loop;
    gated.replace(0,8,"RD50GAT1");
    std::istringstream gateInput(gated);
    CHECK(!execution.load(gateInput));
    gateInput.clear();
    gateInput.seekg(0);
    CHECK(execution.loadPlayback(gateInput) && execution.gated());
    CHECK(execution.steps()==14 && execution.writes()==1 && execution.cpu()->pc==0xae96);
    CHECK(!execution.step());
    for (int i=0; i<3; ++i) {
        const auto trigger=execution.replayNext();
        CHECK(trigger && trigger->instructions==4 && trigger->payload==0x71);
        CHECK(execution.steps()==14 && execution.writes()==1);
        CHECK(execution.cpu()->pc==0xae96 && execution.bus()->work[0x12]==0);
    }
    auto playback=[&](const std::string& bytes) {
        std::istringstream file(bytes);
        return execution.loadPlayback(file);
    };
    CHECK(playback(data) && !execution.gated() && !execution.replayNext());
    auto broken=gated;
    broken.replace(base+0xae96,4,"\x09\xf0\xbf\xf9",4);
    CHECK(!playback(broken) && !execution.bus() && !execution.replayNext());
    broken.replace(base+0xae96,4,"\x09\xf1\x00\xf8",4);
    CHECK(!playback(broken));
    broken=gated;
    broken[8]=127;
    CHECK(!playback(broken));
    // DBNZ C takes N instructions. Include the branch and final store.
    auto bounded=gated;
    bounded.replace(base+0xae96,7,"\xba\x3d\x32\xfe\x2c\x92\xae",7);
    CHECK(playback(bounded));
    const auto zero=execution.replayNext();
    CHECK(zero && zero->instructions==64 && zero->payload==0);
    bounded[base+0xae97]=62;
    CHECK(!playback(bounded) && !execution.gated());
    // MOVM is never executed by the bounded replay, even with C=1.
    bounded.replace(base+0xae96,10,"\x65\x00\xc0\xba\x01\x15\x00\x2c\x92\xae",10);
    CHECK(!playback(bounded));

    // Advance a work-RAM counter and a register on every accepted transfer.
    auto sequence=gated;
    sequence.replace(0,8,"RD50SEQ1");
    const Byte count[]={9,0xf0,0x12,0xc0,0xc1,0xc2,9,0xf1,0x12,0xc0,0x2c,0x92,0xae};
    sequence.replace(base+0xae96,sizeof count,reinterpret_cast<const char*>(count),sizeof count);
    std::istringstream offline(sequence);
    CHECK(!execution.load(offline));
    CHECK(playback(sequence) && execution.replayPeriod()==4 && !execution.step());
    for (unsigned i=0; i<9; ++i) {
        const auto trigger=execution.replayNext();
        CHECK(trigger && trigger->instructions==6 && trigger->payload==1+i%4);
        const auto pos=(i+1)%4;
        CHECK(execution.bus()->work[0x12]==pos && execution.cpu()->registers[2]==pos);
        CHECK(execution.writes()==1+pos && execution.steps()==14+6*pos);
    }
    execution.rewindPlayback();
    CHECK(execution.bus()->work[0x12]==0 && execution.steps()==14 && execution.writes()==1);
    auto limit=sequence;
    limit[8]=123;
    CHECK(playback(limit));
    limit[8]=124;
    CHECK(!playback(limit) && !execution.bus());
    // DBNZ C reaches AE92 three more times and faults on the fourth attempt.
    auto shortRun=sequence;
    shortRun.replace(base+0xae38+11,5,"\xba\x04\x2c\x92\xae",5);
    shortRun.replace(base+0xae96,7,"\x32\x02\x05\xff\x2c\x92\xae",7);
    CHECK(!playback(shortRun) && !execution.cpu());
    shortRun[base+0xae38+12]=5;
    CHECK(playback(shortRun) && execution.writes()==1);

    CHECK(!synth.prepare(48000));
    CHECK(load(data) && synth.prepare(48000));
    const Note start{1,1,69,4,1};
    float l[8]{},r[8]{};
    // A/B is an artificial test mapping. Identical notes get different
    // audio only when the guarded CPU writes change.
    auto ab=sequence;
    ab.replace(0,8,"RD50AB01");
    ab[9]=char(252);
    ab.replace(ab.size()-8,8,"\x7f\xff\xff\xff\xff\xff\x7f\xff",8);
    std::istringstream abOffline(ab);
    CHECK(!execution.load(abOffline));
    CHECK(load(ab) && synth.prepare(48000));
    for (unsigned index=0; index<5; ++index) {
        CHECK(synth.process(l,r,4,&start,1));
        const float expected=index%4 ? -0.0625f : 0.0625f;
        CHECK(l[0]==0 && l[1]==expected && r[2]==-expected && l[3]==0);
    }
    // A synthetic indexed table returns A, B, A, B instead of A, B, B, B.
    const Byte indexed[]={0x2c,0x9c,0xae,0,0,0,0x0a,0x30,0x60,1,0xc3,0x2c,0x92,0xae};
    ab.replace(base+0xae96,sizeof indexed,reinterpret_cast<const char*>(indexed),sizeof indexed);
    ab[15+0x161]=ab[15+0x163]=1;
    CHECK(load(ab) && synth.prepare(48000));
    const Note two[]={start,{3,1,69,5,1}};
    CHECK(synth.process(l,r,6,two,2) && l[1]==0.0625f && l[3]==-0.0625f);
    CHECK(synth.process(l,r,6,two,2) && l[1]==0.0625f && l[3]==-0.0625f);
    auto invalid=ab;
    invalid[9]=char(253);
    CHECK(!load(invalid));
    invalid=ab;
    invalid[15+0x161]=invalid[15+0x163]=0;
    CHECK(!load(invalid));
    invalid=ab;
    invalid.replace(invalid.size()-4,4,ab.substr(ab.size()-8,4));
    CHECK(!load(invalid));
    invalid=ab;
    invalid.replace(invalid.size()-4,4,4,'a');
    CHECK(!load(invalid) && !synth.prepare(48000));
    // A Note Off stops audio without rewinding the CPU. Only a transport
    // reset, re-prepare or a complete cycle returns to the first transfer.
    shortRun[base+0xae38+12]=4;
    shortRun.replace(base+0xae98,2,"\x14\x00",2);
    CHECK(load(shortRun) && synth.prepare(48000));
    const Note pair[]={start,{2,1,69,4,0}};
    for (unsigned index=0; index<5; ++index) {
        CHECK(synth.process(l,r,4,pair,2));
        CHECK(!synth.activeNote() && synth.blockReplays()==1);
        CHECK(synth.blockInstructions()==(index==3 ? 4u : 3u));
        CHECK(l[1]==0.0625f && r[2]==0 && synth.replayPosition()==(index+1)%4);
    }
    synth.reset();
    CHECK(synth.replayPosition()==0 && synth.process(l,r,4,pair,2));
    CHECK(synth.replayPosition()==1 && synth.prepare(96000) && !synth.replayPosition());
    // The preflight does not start audio. Only a Note On replays the CPU.
    CHECK(load(gated) && synth.prepare(48000));
    CHECK(synth.process(l,r,8,nullptr,0) && !synth.triggerSteps());
    for (int i=0; i<8; ++i) CHECK(l[i]==0 && r[i]==0);
    const Note triggers[]={start,{4,1,69,5,0.5f},{5,1,69,5,0}};
    CHECK(synth.process(l,r,4,triggers,1) && synth.triggerSteps()==4);
    CHECK(l[0]==0 && l[1]==0.0625f && r[2]==-0.0625f && r[3]==0);
    synth.reset();
    CHECK(!synth.triggerSteps());
    CHECK(synth.process(l,r,8,triggers,3));
    CHECK(l[1]==0.0625f && r[4]==0.03125f && l[5]==0 && !synth.triggerSteps());
    // A held note cannot tell us whether the CPU replayed twice, or
    // whether a same-frame release masked a successful replay.
    CHECK(synth.blockReplays()==2 && synth.blockInstructions()==8);
    const Note simultaneous[]={{0,1,69,7,1},{0,1,69,8,0.5f},{0,1,69,7,0}};
    CHECK(synth.process(l,r,2,simultaneous,3));
    CHECK(synth.blockReplays()==2 && synth.blockInstructions()==8);
    CHECK(synth.activeNote() && synth.activeNote()->id==8 && l[0]==0.03125f && r[1]==-0.03125f);
    CHECK(synth.process(l,r,1,nullptr,0) && synth.triggerSteps()==4);
    CHECK(!synth.blockReplays() && !synth.blockInstructions());
    CHECK(synth.process(l,r,2,&start,1) && synth.blockReplays()==1);
    CHECK(!synth.process(l,r,1,&start,1));
    CHECK(!synth.blockReplays() && !synth.blockInstructions());
    CHECK(!load(broken) && !synth.prepare(48000));
    CHECK(load(data) && synth.prepare(48000));
    CHECK(synth.process(l,r,2,&start,1) && l[1]==0.0625f && !synth.triggerSteps());
    CHECK(!synth.blockReplays() && !synth.blockInstructions());
    synth.reset();
    CHECK(synth.process(l,r,2,&start,1) && l[0]==0 && l[1]==0.0625f);
    CHECK(synth.process(l,r,2,nullptr,0) && r[0]==-0.0625f && l[1]==0);
    CHECK(synth.prepare(96000));
    const Note events[]={start,{2,1,69,3,0},{4,1,69,4,0}};
    double a[8]{},b[8]{};
    CHECK(synth.process(a,b,8,events,3));
    CHECK(a[1]==0.0625 && a[2]==0 && a[3]==-0.0625 && b[4]==0);
    CHECK(synth.prepare(48000));
    const Note low{0,1,57,4,0.5f};
    CHECK(synth.process(l,r,3,&low,1) && l[0]==0.03125f && r[2]==-0.03125f);
    synth.reset();
    CHECK(synth.process(l,r,2,nullptr,0) && l[0]==0);
    CHECK(!synth.process(l,r,1,&start,1));
    CHECK(!load(data+"x") && !synth.prepare(48000));
    CHECK(!load(data.substr(0,data.size()-1)));
    for (auto index : {0,8,12,15+8192+0xae92}) {
        auto bad=data;
        bad[index]=index==8 ? 2 : 0;
        CHECK(!load(bad) && !synth.prepare(48000));
    }
    auto bad=data;
    bad[9]=char(255);
    CHECK(!load(bad));
    CHECK(load(data) && synth.prepare(44100));
    CHECK(synth.process(l,r,8,&start,1) && l[1]==0.0625f && r[2]<0 && l[3]==0);
}
