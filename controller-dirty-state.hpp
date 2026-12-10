#pragma once
#include "controller-protocol.hpp"
#include <array>
#include <chrono>

namespace controller_ui {
// UI session state; caller serializes access with controller_mutex. Not a
// profile field or a server-side authorization mechanism.
class DirtyState {
public:
    using Clock=std::chrono::steady_clock;
    bool dirty() const {
        for (const auto &row : entries_) for (const auto &e : row)
            if (e.tracked && e.original != e.current) return true;
        return false;
    }
    bool pending() const { return pending_.serial != 0; }
    bool begin(const controller::Command &cmd, const controller::Snapshot &state, Clock::time_point now) {
        if (pending() || !cmd.serial || !controller::valid(cmd)) return false;
        const auto t=static_cast<std::size_t>(cmd.target), k=controller::index(cmd.knob);
        if (t>=state.nodes.size() || k>=state.nodes[t].values.size()) return false;
        const auto &n=state.nodes[t];
        if (n.statuses[k]!=controller::Status::Ok || n.values[k]==0xffffffffu) return false;
        pending_=cmd; before_=normalize(cmd.knob,n.values[k]); deadline_=now+std::chrono::seconds(20);
        return true;
    }
    bool observe(const controller::Command &ack) {
        if (!pending() || ack.serial!=pending_.serial || ack.target!=pending_.target ||
            ack.knob!=pending_.knob || ack.status==controller::Status::Pending) return false;
        if (ack.status==controller::Status::Ok && ack.value!=0xffffffffu) {
            auto &e=entries_[static_cast<unsigned>(ack.target)][controller::index(ack.knob)];
            const auto v=normalize(ack.knob,ack.value);
            if (!e.tracked && v!=before_) { e.tracked=true; e.original=before_; }
            if (e.tracked) e.current=v;
        }
        pending_={}; return true;
    }
    // The controller bounds SET execution. A missing reply is not evidence
    // of an actual change; the UI may issue another operation after timeout.
    bool expire(Clock::time_point now) {
        if (!pending() || now<deadline_) return false;
        pending_={}; return true;
    }
    void persisted() { entries_={}; }
private:
    struct Entry { bool tracked=false; std::uint32_t original=0,current=0; };
    static std::uint32_t normalize(controller::Knob k,std::uint32_t v) {
        return k==controller::Knob::CpuWeight && v==0xfffffffeu ? 100u : v;
    }
    std::array<std::array<Entry,7>,4> entries_{};
    controller::Command pending_{};
    std::uint32_t before_=0;
    Clock::time_point deadline_{};
};
} // namespace controller_ui
