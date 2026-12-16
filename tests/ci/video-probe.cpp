// CI-only playback smoke test in the actual QM multimedia client container.
// Does not change Engine state, tuning, profiles or resource settings.
#include "services.hpp"
#include "vsomeip-identity.hpp"
#include "mm-video-protocol.hpp"
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <iostream>
#include <mutex>
#include <set>
#include <thread>

int main() {
    using namespace mm_stream;
    using Clock=std::chrono::steady_clock;
    auto app=vsomeip::runtime::get()->create_application("Multimedia client");
    if (!app || !vsomeip_identity::init(app,MULTIMEDIA_CLIENT_ID)) return 1;
    const auto session=static_cast<std::uint64_t>(Clock::now().time_since_epoch().count());
    std::mutex mutex; std::condition_variable cv;
    bool available=false,catalog_received=false,catalog_ok=false,stopped=false,failed=false;
    bool radio_off=false;
    app->register_message_handler(RADIO_SERVICE_ID,RADIO_INSTANCE_ID,RADIO_IS_PLAYING_METHOD_ID,
        [&](const std::shared_ptr<vsomeip::message> &msg){
            const auto payload=msg->get_payload();
            std::lock_guard<std::mutex> l(mutex);
            radio_off=msg->get_message_type()==vsomeip::message_type_e::MT_RESPONSE &&
                payload && payload->get_length()==4 && payload_get_arg(payload)==0;
            cv.notify_all();
        });
    unsigned frames=0; std::uint32_t last_sequence=0,stop_serial=0;
    app->register_availability_handler(RADIO_SERVICE_ID,RADIO_INSTANCE_ID,
        [&](vsomeip::service_t,vsomeip::instance_t,bool online){
            std::lock_guard<std::mutex> l(mutex); available=online; cv.notify_all();
        });
    app->register_message_handler(RADIO_SERVICE_ID,RADIO_INSTANCE_ID,RADIO_VIDEO_CONTROL_METHOD_ID,
        [&](const std::shared_ptr<vsomeip::message> &msg){
            auto p=msg->get_payload(); if (!p) return;
            Catalog list; Status status;
            std::lock_guard<std::mutex> l(mutex);
            if (decode(p->get_data(),p->get_length(),list) && list.session==session && list.serial==1) {
                catalog_received=true;
                catalog_ok=list.ok && std::any_of(list.entries.begin(),list.entries.end(),
                    [](const Entry&e){return e.name=="city-traffic.ansi" && !e.directory;});
            } else if (decode(p->get_data(),p->get_length(),status) && status.session==session) {
                if (stop_serial && status.serial==stop_serial) stopped=status.state==State::Idle;
                else if (status.state==State::Error || status.state==State::Idle) failed=true;
            }
            cv.notify_all();
        });
    app->register_message_handler(RADIO_SERVICE_ID,RADIO_INSTANCE_ID,RADIO_VIDEO_FRAME_EVENT_ID,
        [&](const std::shared_ptr<vsomeip::message> &msg){
            auto p=msg->get_payload(); Frame f;
            if (!p || !decode(p->get_data(),p->get_length(),f) || f.session!=session) return;
            std::lock_guard<std::mutex> l(mutex);
            if (f.width!=100 || f.height!=30 || f.fps!=10 || f.control_serial<2) failed=true;
            else if (!frames || newer(f.sequence,last_sequence)) {++frames;last_sequence=f.sequence;}
            cv.notify_all();
        });
    app->request_event(RADIO_SERVICE_ID,RADIO_INSTANCE_ID,RADIO_VIDEO_FRAME_EVENT_ID,
        std::set<vsomeip::eventgroup_t>{RADIO_VIDEO_EVENTGROUP_ID},
        vsomeip::event_type_e::ET_EVENT,vsomeip::reliability_type_e::RT_RELIABLE);
    app->subscribe(RADIO_SERVICE_ID,RADIO_INSTANCE_ID,RADIO_VIDEO_EVENTGROUP_ID);
    app->request_service(RADIO_SERVICE_ID,RADIO_INSTANCE_ID);
    std::thread worker([&]{app->start();});
    std::uint32_t serial=0;
    auto send=[&](Action action,const std::string &name=std::string()){
        auto r=vsomeip::runtime::get()->create_request();
        r->set_service(RADIO_SERVICE_ID);r->set_instance(RADIO_INSTANCE_ID);r->set_method(RADIO_VIDEO_CONTROL_METHOD_ID);
        auto p=vsomeip::runtime::get()->create_payload();p->set_data(encode(Command{session,++serial,action,name}));
        r->set_payload(p);app->send(r);
    };
    bool ok=false, started=false;
    {
        std::unique_lock<std::mutex> l(mutex);
        if (cv.wait_for(l,std::chrono::seconds(10),[&]{return available;})) {
            l.unlock();
            app->send(new_request(RADIO_IS_PLAYING_METHOD_ID,0));
            send(Action::List);
            l.lock();
            if (cv.wait_for(l,std::chrono::seconds(5),[&]{return radio_off && catalog_received;}) && catalog_ok) {
                l.unlock();send(Action::Start,"city-traffic.ansi");started=true;l.lock();
                const auto deadline=Clock::now()+std::chrono::seconds(10);
                while (!failed && available && frames<3 && Clock::now()<deadline) {
                    cv.wait_for(l,std::chrono::seconds(1),[&]{return failed||!available||frames>=3;});
                    if (!failed && available && frames<3) {l.unlock();send(Action::Run);l.lock();}
                }
                ok=!failed && available && frames>=3;
            }
        }
        if (started) {
            stop_serial=serial+1;
            l.unlock();send(Action::Stop);l.lock();
            ok=cv.wait_for(l,std::chrono::seconds(3),[&]{return stopped;}) && ok;
        }
        std::cout<<"CI: radio off="<<radio_off<<" video catalog="<<catalog_ok<<" distinct frames="<<frames<<" stopped="<<stopped<<'\n'<<std::flush;
    }
    app->stop();worker.join();
    if (!ok) {std::cerr<<"CI: Multimedia server video stream not verified\n";return 1;}
    std::cout<<"CI: Multimedia server video stream passed\n";
    return 0;
}
