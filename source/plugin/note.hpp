#pragma once

namespace d50::diagnostic {
struct Note {
    int frame, channel, pitch, id;
    float velocity; // zero means off

    bool matches(const Note& other) const noexcept {
        return pitch==other.pitch && channel==other.channel && (id<0 || other.id<0 || id==other.id);
    }
};

inline bool validNotes(const Note* notes, unsigned count, int frames) {
    if (count && !notes) return false;
    for (unsigned i=0; i<count; ++i) {
        const auto& n=notes[i];
        if (n.frame<0 || n.frame>=frames || (i && n.frame<notes[i-1].frame) ||
            n.channel<0 || n.channel>15 || n.pitch<0 || n.pitch>127 ||
            !(n.velocity>=0 && n.velocity<=1)) return false;
    }
    return true;
}
}
