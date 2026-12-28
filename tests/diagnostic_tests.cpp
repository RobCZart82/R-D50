#include "../source/plugin/diagnostic.hpp"
#include <iostream>
#include <limits>

#define CHECK(x) do { if (!(x)) { std::cerr << "Failed line " << __LINE__ << '\n'; return 1; } } while(false)

int main() {
    using namespace d50::diagnostic;
    static Instrument synth;
    std::array<float,1024> l{},r{};
    CHECK(!synth.process(l.data(),r.data(),1,nullptr,0));
    CHECK(!synth.prepare(44100.5) && !synth.prepare(std::numeric_limits<double>::quiet_NaN()));
    const Note events[]={{13,0,69,4,1},{64,0,69,3,0},{128,1,69,4,0},{999,0,69,4,0}};
    for (int rate : {44100,48000,96000}) {
        CHECK(synth.prepare(rate));
        CHECK(synth.process(l.data(),r.data(),1024,events,4) && l==r);
        float peak=0;
        for (int i=0; i<1024; ++i) {
            if (i<13 || i>=999) CHECK(l[i]==0);
            peak=std::max(peak,std::abs(l[i]));
        }
        CHECK(peak>0.06f && peak<=0.0625f && l[13]>0);
        const int half=int(std::round(rate/880.0));
        CHECK(l[13+half-2]>0 && l[13+half+1]<0);
        synth.reset();
        std::array<double,1024> dl{},dr{};
        CHECK(synth.process(dl.data(),dr.data(),999,events,3));
        const Note off{0,0,69,4,0};
        CHECK(synth.process(dl.data()+999,dr.data()+999,25,&off,1));
        CHECK(dl==dr && std::equal(dl.begin(),dl.end(),l.begin()));
    }
    const Note chord[]={{0,0,60,8,1},{0,0,69,9,0.5f},{1,0,60,8,0}};
    CHECK(synth.process(l.data(),r.data(),256,chord,3));
    CHECK(*std::max_element(l.begin(),l.begin()+256)<0.032f && l[1]!=0);
    l.fill(7);
    for (auto bad : {Note{3,0,69,1,1},Note{-1,0,69,1,1},Note{0,0,128,1,1},
                     Note{0,16,69,1,1},Note{0,0,69,1,std::numeric_limits<float>::quiet_NaN()}})
        CHECK(!synth.process(l.data(),r.data(),3,&bad,1) && l[0]==7);
    CHECK(!synth.process(l.data(),r.data(),3,chord,Instrument::maxNotes+1));
    CHECK(synth.process(l.data(),r.data(),3,nullptr,0) && l[0]!=0);
    synth.reset();
    CHECK(synth.process(l.data(),r.data(),3,nullptr,0) && l[0]==0);
    std::array<Note,Instrument::maxNotes> full{};
    for (auto& n : full) n={0,0,69,8,1};
    CHECK(synth.process(l.data(),r.data(),3,full.data(),full.size()) && l[0]!=0);
}
