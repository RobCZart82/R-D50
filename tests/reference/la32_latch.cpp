// Optional standalone check against an external checkout. No ROM required.
#undef NDEBUG
#include "la32.h"
#include <cassert>
int main() {
    la32Lib::LA32 chip;
    chip.write(0, 9);
    chip.write(1, 21);
    for (unsigned i=1; i<=127; ++i) chip.write(0,i);
    assert(chip.voice(0).regs.ramp[0].rate==9);
    assert(chip.voice(0).regs.ramp[0].target==21);
    chip.write(1, 17);
    assert(chip.voice(0).regs.ramp[0].rate==127);
    assert(chip.voice(0).regs.ramp[0].target==17);
}
