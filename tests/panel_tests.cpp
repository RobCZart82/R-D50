#include "../source/plugin/panel.hpp"
#include <iostream>
#include <iomanip>
#include <cstdlib>

struct SVG {
    int id=0;
    void color(unsigned c) {
        std::cout << '#' << std::hex << std::setfill('0') << std::setw(6) << c << std::dec;
    }
    void box(double x,double y,double w,double h,double r,unsigned a,unsigned b) {
        if(w<=0 || h<=0 || x<0 || y<0 || x+w>1280 || y+h>480) std::abort();
        if(a!=b) {
            std::cout << "<linearGradient id='g" << ++id << "' x2='0' y2='1'><stop stop-color='";
            color(a);
            std::cout << "'/><stop offset='1' stop-color='";
            color(b);
            std::cout << "'/></linearGradient>\n";
        }
        std::cout << "<rect x='" << x << "' y='" << y << "' width='" << w << "' height='" << h
                  << "' rx='" << r << "' fill='";
        if(a==b) color(a);
        else std::cout << "url(#g" << id << ")";
        std::cout << "'/>\n";
    }
    void text(double x,double y,double size,const std::string& s,unsigned c) {
        std::cout << "<text x='" << x << "' y='" << y+size*.35 << "' font-size='" << size << "' fill='";
        color(c);
        std::cout << "'>" << s << "</text>\n";
    }
};

int main(int argc,char** argv) {
    using namespace rdpanel;
    if(tab(900,30)!=0 || tab(1010,30)!=1 || tab(1120,30)!=2 || tab(850,30)!=-1 ||
       slider(64)!=0 || slider(164)!=50 || slider(300)!=100) return 1;
    State s;
    float l[256],r[256];
    std::fill_n(l,256,1.f);
    std::fill_n(r,256,1.f);
    float* out[]={l,r};
    s.level=0;
    s.apply(out,128);
    s.level=100;
    float* tail[]={l+128,r+128};
    s.apply(tail,128);
    for(int i=0;i<256;i++)
        if(l[i]!=r[i] || l[i]!=(i<128 ? 127-i : i-127)/128.f) return 1;
    int mode=argc>1 ? std::atoi(argv[1]) : 0;
    if(mode<0 || mode>2) return 2;
    std::cout << "<svg xmlns='http://www.w3.org/2000/svg' width='3840' height='" << height(mode)*3
              << "' viewBox='0 0 1280 " << height(mode)
              << "' font-family='DejaVu Sans' font-weight='bold' text-anchor='middle'>\n";
    SVG svg;
    draw(svg,mode,(64<<8)|108,78,true);
    std::cout << "</svg>\n";
}
