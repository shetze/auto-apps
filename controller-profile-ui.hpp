#pragma once
#include "demo-profiles.hpp"
#include <chrono>
#include <cwchar>
#include <functional>

namespace controller_ui {
// UI-thread-only profile state machine. No blocking IPC or ncurses calls.
class Profiles {
public:
    using Clock=std::chrono::steady_clock;
    using Time=Clock::time_point;
    using Packet=demo_profiles::Packet;
    using Operation=demo_profiles::Operation;
    using SendProfile=std::function<void(const Packet&)>;
    using SendTune=std::function<void(const controller::Command&)>;
    enum class Mode { Closed, Name, Listing, Select, Loading, Saving, Applying };
    Mode mode()const{return mode_;}
    bool open()const{return mode_!=Mode::Closed;}
    const std::string &name()const{return name_;}
    const std::vector<std::string>& names()const{return names_;}
    std::size_t selected()const{return selected_;}
    const std::string &message()const{return message_;}
    std::uint64_t persisted_generation()const{return persisted_generation_;}
    std::string progress()const{return std::to_string(applied_)+" / "+std::to_string(commands_.size());}
    void begin_save(){reset();mode_=Mode::Name;message_="Enter a profile name (defaults applies at next boot).";}
    void begin_load(Time now,std::uint32_t &serial,const SendProfile &send){reset();request(Operation::List,"",Mode::Listing,now,serial,send);}
    // Named presentation operations avoid guessing the sorted menu index.
    // Caller must still hold the same live tuning grant as the interactive UI.
    bool begin_named(Operation op,const std::string &name,Time now,std::uint32_t &serial,const SendProfile &send){
        if(open() || (op!=Operation::Save && op!=Operation::Load) || !demo_profiles::valid_name(name) ||
           (op==Operation::Save && name=="defaults")) return false;
        reset(); request(op,name,op==Operation::Save?Mode::Saving:Mode::Loading,now,serial,send);return true;
    }
    void append(wint_t c){if(mode_!=Mode::Name||c>127||name_.size()>=48)return;auto n=name_+static_cast<char>(c);if(demo_profiles::valid_name(n)) name_=n;}
    void backspace(){if(mode_==Mode::Name&&!name_.empty())name_.pop_back();}
    void move(int delta){if(mode_==Mode::Select&&!names_.empty()){auto n=static_cast<int>(selected_)+delta;selected_=static_cast<std::size_t>(std::max(0,std::min(n,static_cast<int>(names_.size())-1)));}}
    void confirm(Time now,std::uint32_t &serial,const SendProfile &send){
        if(mode_==Mode::Name && demo_profiles::valid_name(name_)) request(Operation::Save,name_,Mode::Saving,now,serial,send);
        else if(mode_==Mode::Select&&!names_.empty()) request(Operation::Load,names_[selected_],Mode::Loading,now,serial,send);
    }
    void cancel(){if(mode_==Mode::Applying) finish("Profile stopped; already confirmed changes retained (in-flight SET may complete).");
        else if(mode_==Mode::Saving) finish("Save cancelled locally; the in-flight save may complete.");
        else finish("Profile selection cancelled.");}
    void unavailable(){if(open()) finish(mode_==Mode::Applying?"Profile interrupted; confirmed changes retained, in-flight SET may complete.":"Profile operation interrupted (request may have completed).");}
    bool receive(const Packet &p,const demo_profiles::Config &active,const controller::Snapshot &state,
                 Time now,std::uint32_t &serial,const SendTune &send){
        if(!open()||p.serial!=pending_.serial||p.op!=pending_.op||p.name!=pending_.name||
           (mode_!=Mode::Listing&&mode_!=Mode::Loading&&mode_!=Mode::Saving))return false;
        if(p.status!=controller::Status::Ok){finish(std::string("Profile request failed: ")+controller::status_name(p.status));return true;}
        if(mode_==Mode::Saving){++persisted_generation_;finish("Saved /etc/auto-apps/"+p.name+(p.name=="defaults"?" (active at next boot).":""));return true;}
        if(mode_==Mode::Listing){
            if(!demo_profiles::list_names(p.data,names_)){finish("Invalid profile list.");return true;}
            mode_=Mode::Select;selected_=0;message_=names_.empty()?"No profiles stored.":"Select a profile; Enter loads it.";return true;
        }
        demo_profiles::Config desired;
        if(!demo_profiles::parse(p.data,desired)||!demo_profiles::plan(desired,active,state,commands_)){
            finish("Cannot load: invalid profile, startup-only settings differ, or current resources unavailable.");return true;
        }
        mode_=Mode::Applying;applied_=0;name_=p.name;
        if(commands_.empty()){++persisted_generation_;finish("Profile already active: "+name_);}
        else next(now,serial,send);
        return true;
    }
    bool tick(const controller::Snapshot &state,Time now,std::uint32_t &serial,const SendTune &send){
        if(!open()||mode_==Mode::Name||mode_==Mode::Select)return false;
        if(mode_==Mode::Applying&&state.last.serial==pending_command_.serial&&state.last.status!=controller::Status::Pending){
            const auto &a=state.last;
            const bool value_matches=a.value==pending_command_.value ||
                (a.knob==controller::Knob::Affinity&&pending_command_.value==0&&a.value!=0&&a.value!=0xffffffffu);
            if(a.status!=controller::Status::Ok||a.target!=pending_command_.target||a.knob!=pending_command_.knob||!value_matches){
                finish("Profile partially applied ("+progress()+"): "+controller::status_name(a.status)+" or read-back mismatch.");return true;
            }
            ++applied_;
            if(applied_==commands_.size()){++persisted_generation_;finish("Loaded profile "+name_+" ("+progress()+" confirmed).");}
            else next(now,serial,send);
            return true;
        }
        if(now>=deadline_){finish(mode_==Mode::Applying?"Profile timed out ("+progress()+"); in-flight SET may complete.":"Profile request timed out; operation may have completed.");return true;}
        return false;
    }
private:
    void reset(){name_.clear();names_.clear();commands_.clear();selected_=applied_=0;pending_=Packet{};message_.clear();}
    void finish(std::string text){message_=std::move(text);mode_=Mode::Closed;}
    void request(Operation op,const std::string &name,Mode mode,Time now,std::uint32_t &serial,const SendProfile &send){
        pending_=Packet{++serial,op,controller::Status::Pending,name,{}};mode_=mode;
        message_="Waiting for profile response...";deadline_=now+std::chrono::seconds(15);send(pending_);
    }
    void next(Time now,std::uint32_t &serial,const SendTune &send){
        pending_command_=commands_[applied_];pending_command_.serial=++serial;
        deadline_=now+std::chrono::seconds(15);message_="Applying profile: "+progress();send(pending_command_);
    }
    Mode mode_=Mode::Closed;
    std::uint64_t persisted_generation_=0;
    std::string name_,message_;
    std::vector<std::string> names_;
    std::vector<controller::Command> commands_;
    std::size_t selected_=0,applied_=0;
    Packet pending_{};controller::Command pending_command_{};Time deadline_{};
};
} // namespace controller_ui
