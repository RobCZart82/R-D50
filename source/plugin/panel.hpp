#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>

namespace rdpanel {
using Color=unsigned;
constexpr int width=1280;
inline int height(int mode) { return mode==1 ? 240 : 480; }
constexpr Color ink=0xe6e6e1, muted=0xb3b9c1, mint=0x65dbbd, dark=0x11151a;

// ViewRect uses signed 32-bit coordinates. Validate before calling its
// subtraction-based accessors or committing a host resize.
template<class Rect>
bool validSize(const Rect& r) {
    constexpr auto max=std::numeric_limits<std::int32_t>::max();
    auto w=std::int64_t(r.right)-r.left, h=std::int64_t(r.bottom)-r.top;
    return w>0 && w<=max && h>0 && h<=max;
}

template<class Rect>
bool constrain(Rect& r,int mode) {
    constexpr auto max=std::numeric_limits<std::int32_t>::max();
    auto w=std::clamp<std::int64_t>(std::int64_t(r.right)-r.left,640,3840);
    auto h=(w*height(mode)+width/2)/width;
    if(r.left+w>max || r.top+h>max) return false;
    r.right=std::int32_t(r.left+w);
    r.bottom=std::int32_t(r.top+h);
    return true;
}

// The audio thread publishes a single coherent note snapshot per block.
struct State {
    static_assert(std::atomic<int>::is_always_lock_free);
    std::atomic<int> note{0}, level{100};
    float gain=1;
    template<class T>
    void apply(T** out, int frames) {
        float target=level.load(std::memory_order_relaxed)*0.01f;
        if (gain==target && target==1) return;
        for (int i=0;i<frames;++i) {
            gain+=std::clamp(target-gain,-1.f/128,1.f/128);
            out[0][i]*=gain;
            out[1][i]*=gain;
        }
    }
};

inline int tab(double x,double y) {
    return y>=12 && y<=48 && x>=872 && x<1232 ? int((x-872)/120) : -1;
}
inline int slider(double x) { return int(std::clamp((x-64)/2,0.,100.)+.5); }

// Coordinates are logical panel units. Backends provide box and centred text.
template<class Canvas>
void draw(Canvas& c,int mode,int note,int level,bool pcm) {
    const int pitch=note ? note>>8 : -1, velocity=note&255;
    auto box=[&](double x,double y,double w,double h,double r,Color a,Color b=0) {
        c.box(x,y,w,h,r,a,b ? b : a);
    };
    auto label=[&](double x,double y,double size,std::string s,Color color=ink) {
        c.text(x,y,size,s,color);
    };
    box(0,0,width,height(mode),0,0x353942,0x16181d);
    box(0,0,width,60,0,0x191c22);
    label(97,30,31,"R-D50");
    label(317,31,13,"LINEAR ARITHMETIC   /   LAB",muted);
    const char* tabs[]={"CLASSIC","RACK","EDITOR"};
    for (int i=0;i<3;i++) {
        box(874+120*i,12,116,36,5,i==mode ? mint : 0x30353e);
        label(932+120*i,30,13,tabs[i],i==mode ? dark : ink);
    }
    box(0,60,width,3,0,mint);
    for (int x : {18,1248}) for (int y : {78,211}) {
        box(x,y,14,14,7,0x0c0e12,0x545861);
        box(x+3,y+6,8,2,1,0x111216);
    }
    label(164,103,14,"OUTPUT   /   "+std::to_string(level)+"%",mint);
    for(int i=0;i<=20;i++) box(64+10*i,i%5 ? 133 : 128,1, i%5 ? 5 : 10,0,muted);
    box(60,154,208,9,4,0x06080a,0x44484e);
    if(level) box(64,157,2*level,2,1,mint);
    int f=64+level*2;
    box(f-15,142,30,39,4,0x090b0e);
    box(f-13,143,26,34,3,0xe3e3da,0x767980);
    box(f-1,143,2,34,0,0x202129);
    label(65,201,11,"0",muted);
    label(264,201,11,"100",muted);
    box(320,86,607,130,9,0x101217,0x57595f);
    box(323,89,601,123,7,0x080c10);
    box(338,101,571,99,4,0x79afa3,0xb4e3bf);
    label(624,131,23,pcm ? "PCM   /   CHECKPOINT" : "SINE   /   DIAGNOSTIC",0x102e27);
    label(624,171,18,note ? "NOTE  "+std::to_string(pitch)+"     VELOCITY  "+std::to_string(velocity) : "READY    /    WAITING FOR MIDI",0x193e36);
    label(1086,101,14,"MIDI    /    MONO",muted);
    for(int i=0;i<16;++i) {
        box(968+i*15,132,12,29,2,0x121418);
        box(970+i*15,134,8,24,1,velocity>i*8 ? (i>12 ? 0xff956b : mint) : 0x384740);
    }
    label(1086,191,12,"NOTE VELOCITY",muted);
    if(mode==1) return;
    box(0,235,width,245,0,0x0d0f14,0x252a32);
    if(mode==2) {
        label(640,279,16,"MIDI MONITOR    /    128 NOTES",mint);
        for(int i=0;i<128;i++) {
            double x=64+9*i;
            box(x,315,7,94,2,i==pitch ? mint : (i%12==0 ? 0x626e79 : 0x363e47));
            if(i%12==0) label(x+3,433,13,"C"+std::to_string(i/12-1),muted);
        }
        return;
    }
    constexpr int white[]={0,2,4,5,7,9,11};
    for(int i=0;i<36;i++) {
        int n=36+i/7*12+white[i%7], x=28+i*34;
        box(x,246,33,214,3,0xaeadab,0x777c81);
        box(x,246,33,207,3,n==pitch ? 0x479c89 : 0xbfc2c2,n==pitch ? mint : 0xfffdf4);
        if(i%7==0) label(x+16,429,11,"C"+std::to_string(i/7+2),0x535960);
    }
    for(int i=0;i<35;i++) {
        if(i%7==2 || i%7==6) continue;
        int n=37+i/7*12+white[i%7], x=51+i*34;
        box(x,245,21,140,3,0x050608);
        box(x+2,246,17,129,2,0x262933,n==pitch ? mint : 0x101216);
        box(x+3,372,15,3,1,n==pitch ? ink : 0x484c54);
    }
}
}
