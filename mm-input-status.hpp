#pragma once

#include "drive-protocol.hpp"
#include <string>

namespace mm_input {
// This is an input echo, not an acknowledgement or a vehicle state. Both
// physical shortcuts and the presentation's executable cues use this path.
// Synchronization, host-only cues and private text input never replace it.
class Status {
public:
    void observe(const std::string &input, bool private_text=false) {
        if (private_text || input.empty() || input.rfind("WAIT:",0)==0 ||
            input.rfind("PREFETCH:",0)==0 || input.rfind("CHECK:",0)==0 || input.rfind("HOST:",0)==0 ||
            input=="HANDOFF" || (input=="SYNC" || input.rfind("SYNC:",0)==0) || input.rfind("HOLD:",0)==0) return;
        last_=input;
    }
    std::string label(const drive::Journey &journey) const {
        const std::string state=drive::journey_label(journey);
        if (last_.empty()) return state;
        return journey.automatic() ? last_+" / "+state : last_;
    }
private:
    std::string last_;
};

// Give back space to the remaining status fields on smaller terminals.
// The unabridged input remains available in the monitor/controller views.
inline std::string fit(const std::string &input, std::size_t width) {
    if (input.size()<=width) return input;
    if (!width) return {};
    return input.substr(0,width-1)+"~";
}
} // namespace mm_input
