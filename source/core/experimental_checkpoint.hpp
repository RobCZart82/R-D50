#pragma once
#include "experimental_f8.hpp"

namespace d50::experimental {
// Same hypotheses as the four reference paths in compare_polls.py.
inline F8Options prepareCheckpoint(Bus& bus, unsigned target, unsigned polls) {
    bus.bank=4;
    bus.traceE7Write=bus.traceF8Write=[](Word,Byte) {};
    bus.f9bfSample=0x5a;
    bus.captureF8=true;
    F8Options options;
    options.forward=options.forwardAfter=true;
    options.retries=0;
    options.afterSample=0;
    options.ae92Remaining=target;
    options.polls=polls;
    return options;
}
}
