#import <AppKit/AppKit.h>
#include "pluginterfaces/gui/iplugview.h"
#include "panel.hpp"
#include <cstring>
#include <memory>

namespace {
NSColor* rgb(unsigned c) {
    return [NSColor colorWithSRGBRed:(c>>16)/255. green:((c>>8)&255)/255. blue:(c&255)/255. alpha:1];
}
struct Canvas {
    void box(double x,double y,double w,double h,double r,unsigned a,unsigned b) {
        auto path=[NSBezierPath bezierPathWithRoundedRect:NSMakeRect(x,y,w,h) xRadius:r yRadius:r];
        if(a==b) { [rgb(a) setFill]; [path fill]; }
        else {
            auto gradient=[[NSGradient alloc] initWithStartingColor:rgb(a) endingColor:rgb(b)];
            [gradient drawInBezierPath:path angle:90];
        }
    }
    void text(double x,double y,double size,const std::string& s,unsigned color) {
        NSString* str=[NSString stringWithUTF8String:s.c_str()];
        auto attrs=@{NSFontAttributeName:[NSFont boldSystemFontOfSize:size],
                     NSForegroundColorAttributeName:rgb(color)};
        NSSize bounds=[str sizeWithAttributes:attrs];
        [str drawAtPoint:NSMakePoint(x-bounds.width/2,y-bounds.height/2) withAttributes:attrs];
    }
};
}

// Both bundles may be loaded in the same Objective-C runtime.
#ifdef RD50_CHECKPOINT
#define RDPanelView RD50CheckpointPanelView
#else
#define RDPanelView RD50DiagnosticPanelView
#endif
@interface RDPanelView : NSView {
@public
    std::shared_ptr<rdpanel::State> state;
    int mode;
    void (^changeMode)(int);
    NSTimer* timer;
    int lastNote, lastLevel;
    BOOL sliding;
}
@end

@implementation RDPanelView
- (BOOL)isFlipped { return YES; }
- (CGFloat)panelScale {
    NSSize s=self.bounds.size;
    return MIN(s.width/1280.,s.height/rdpanel::height(mode));
}
- (NSPoint)originForScale:(CGFloat)scale {
    return NSMakePoint((self.bounds.size.width-1280*scale)/2,
                       (self.bounds.size.height-rdpanel::height(mode)*scale)/2);
}
- (void)drawRect:(NSRect)dirty {
    [rgb(0x121419) setFill];
    NSRectFill(dirty);
    CGFloat z=[self panelScale];
    if(z<=0) return;
    NSPoint o=[self originForScale:z];
    [NSGraphicsContext saveGraphicsState];
    NSAffineTransform* tx=[NSAffineTransform transform];
    [tx translateXBy:o.x yBy:o.y];
    [tx scaleBy:z];
    [tx concat];
    Canvas c;
    lastNote=state->note.load();
    lastLevel=state->level.load();
#ifdef RD50_CHECKPOINT
    constexpr bool pcm=true;
#else
    constexpr bool pcm=false;
#endif
    rdpanel::draw(c,mode,lastNote,lastLevel,pcm);
    [NSGraphicsContext restoreGraphicsState];
}
- (void)poll:(NSTimer*)sender {
    if(lastNote!=state->note.load() || lastLevel!=state->level.load()) self.needsDisplay=YES;
}
- (void)mouseDown:(NSEvent*)e {
    CGFloat z=[self panelScale];
    if(z<=0) return;
    NSPoint p=[self convertPoint:e.locationInWindow fromView:nil], o=[self originForScale:z];
    double x=(p.x-o.x)/z,y=(p.y-o.y)/z;
    int next=rdpanel::tab(x,y);
    sliding=x>=48 && x<=280 && y>=132 && y<=184;
    if(sliding) [self mouseDragged:e];
    else if(next>=0 && next!=mode && changeMode) changeMode(next);
}
- (void)mouseDragged:(NSEvent*)e {
    CGFloat z=[self panelScale];
    if(!sliding || z<=0) return;
    NSPoint p=[self convertPoint:e.locationInWindow fromView:nil];
    state->level.store(rdpanel::slider((p.x-[self originForScale:z].x)/z));
    self.needsDisplay=YES;
}
- (void)mouseUp:(NSEvent*)e { sliding=NO; }
@end

namespace rdpanel {
using namespace Steinberg;
class Editor final : public IPlugView {
    std::atomic<uint32> refs{1};
    std::shared_ptr<State> state;
    RDPanelView* view=nil;
    IPlugFrame* frame=nullptr;
    ViewRect size{0,0,1024,384};
    int mode=0;
    void select(int next) {
        mode=next;
        view->mode=next;
        view.needsDisplay=YES;
        ViewRect request=size;
        checkSizeConstraint(&request);
        if(frame) frame->resizeView(this,&request);
    }
public:
    explicit Editor(std::shared_ptr<State> s):state(std::move(s)) {}
    ~Editor() { removed(); setFrame(nullptr); }
    tresult queryInterface(const TUID id,void** out) override {
        if(!out) return kInvalidArgument;
        *out=nullptr;
        if(!id || (std::memcmp(id,IPlugView_iid,16) && std::memcmp(id,FUnknown_iid,16))) return kNoInterface;
        *out=static_cast<IPlugView*>(this);
        addRef();
        return kResultOk;
    }
    uint32 addRef() override { return ++refs; }
    uint32 release() override { auto n=--refs; if(!n) delete this; return n; }
    tresult isPlatformTypeSupported(FIDString t) override {
        return t && !std::strcmp(t,kPlatformTypeNSView) ? kResultTrue : kResultFalse;
    }
    tresult attached(void* parent,FIDString t) override {
        if(view || !parent || isPlatformTypeSupported(t)!=kResultTrue) return kResultFalse;
        view=[[RDPanelView alloc] initWithFrame:NSMakeRect(0,0,size.getWidth(),size.getHeight())];
        view->state=state;
        view->mode=mode;
        view->changeMode=^(int m){ this->select(m); };
        [(__bridge NSView*)parent addSubview:view];
        view->timer=[NSTimer scheduledTimerWithTimeInterval:1./30 target:view selector:@selector(poll:) userInfo:nil repeats:YES];
        return kResultOk;
    }
    tresult removed() override {
        if(view) {
            [view->timer invalidate];
            view->timer=nil;
            view->changeMode=nil;
            [view removeFromSuperview];
            view=nil;
        }
        return kResultOk;
    }
    tresult getSize(ViewRect* r) override { if(!r) return kInvalidArgument; *r=size; return kResultOk; }
    tresult onSize(ViewRect* r) override {
        if(!r || r->getWidth()<=0 || r->getHeight()<=0) return kInvalidArgument;
        size=*r;
        [view setFrameSize:NSMakeSize(size.getWidth(),size.getHeight())];
        view.needsDisplay=YES;
        return kResultOk;
    }
    tresult checkSizeConstraint(ViewRect* r) override {
        if(!r) return kInvalidArgument;
        int w=std::clamp<int>(r->getWidth(),640,3840);
        r->right=r->left+w;
        r->bottom=r->top+(w*height(mode)+640)/1280;
        return kResultOk;
    }
    tresult canResize() override { return kResultTrue; }
    tresult setFrame(IPlugFrame* f) override {
        if(f) f->addRef();
        if(frame) frame->release();
        frame=f;
        return kResultOk;
    }
    tresult onFocus(TBool) override { return kResultOk; }
    tresult onWheel(float) override { return kResultFalse; }
    tresult onKeyDown(Steinberg::char16,int16,int16) override { return kResultFalse; }
    tresult onKeyUp(Steinberg::char16,int16,int16) override { return kResultFalse; }
};
IPlugView* makeView(std::shared_ptr<State> s) { return new(std::nothrow) Editor(std::move(s)); }
}
