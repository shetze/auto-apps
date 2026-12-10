#include "mm-video-server.hpp"
#include <cassert>
#include <iostream>
#include <fstream>
#include <unistd.h>
using namespace mm_stream;
using namespace std::chrono;
int main() {
    char path[]="/tmp/mm-video-server-test-XXXXXX";
    const char *root=mkdtemp(path); assert(root);
    const std::string clip=std::string(root)+"/clip.ansi";
    {std::ofstream f(clip); f<<"\033[31mA\033[0m\f\n\033[32mB\033[0m";}
    Server server(root);
    const auto list=server.catalog({1,1,Action::List,{}});
    assert(list.ok && list.entries.size()==1 && list.entries[0].name=="clip.ansi");
    auto now=Server::Clock::now();
    assert(server.command({2,1,Action::Start,"clip.ansi"},now).state==State::Loading);
    assert(server.active(now));
    assert(server.tick(now,false).empty()); // synthetic cycle timed out
    auto data=server.tick(now,true); Frame frame;
    assert(decode(data.data(),data.size(),frame)); assert(frame.session==2 && frame.sequence==0 && frame.cells[0].glyph=='A');
    const auto a=frame.cells[0].fg;
    now=Server::Clock::now();
    assert(server.tick(now+milliseconds(80),true).empty());
    data=server.tick(now+milliseconds(110),true); assert(decode(data.data(),data.size(),frame));
    assert(frame.sequence==1 && frame.cells[0].glyph=='B' && frame.cells[0].fg!=a);
    // Long CPU/mutex stall: advance the media clock, don't queue old frames.
    assert(server.tick(now+milliseconds(350),false).empty());
    data=server.tick(now+milliseconds(550),true); assert(decode(data.data(),data.size(),frame));
    assert(frame.sequence==5 && frame.cells[0].glyph=='B');
    assert(server.command({2,2,Action::Pause,{}},now+milliseconds(560)).state==State::Paused);
    assert(!server.active(now+milliseconds(560)) && server.tick(now+milliseconds(560),true).empty());
    assert(server.tick(now+milliseconds(900),true).empty());
    assert(server.command({2,3,Action::Run,{}},now+milliseconds(960)).state==State::Playing);
    assert(server.tick(now+milliseconds(960),true).empty());
    data=server.tick(now+milliseconds(1010),true); assert(decode(data.data(),data.size(),frame) && frame.sequence==6);
    assert(server.command({2,2,Action::Pause,{}},now+milliseconds(1020)).state==State::Playing); // old serial
    assert(server.command({2,4,Action::Stop,{}},now+milliseconds(1030)).state==State::Idle);
    assert(server.tick(now+milliseconds(1040),true).empty());
    assert(server.command({2,5,Action::Start,"clip.ansi"},now+milliseconds(1050)).state==State::Idle);
    assert(server.command({3,2,Action::Stop,{}},now+milliseconds(1060)).state==State::Idle);
    assert(server.command({3,1,Action::Start,"clip.ansi"},now+milliseconds(1070)).state==State::Idle);
    now=Server::Clock::now();
    assert(server.command({4,1,Action::Start,"clip.ansi"},now).state==State::Loading);
    assert(server.tick(now+seconds(4),true).empty() && !server.active(now+seconds(4)));
    assert(server.command({4,2,Action::Run,{}},now+seconds(4)).state==State::Idle);
    assert(server.command({5,1,Action::Start,"missing.ansi"},now).state==State::Loading);
    assert(server.tick(now,true).empty());
    assert(server.command({5,2,Action::Run,{}},now).state==State::Error);
    unlink(clip.c_str()); rmdir(root);
    std::cout<<"mm-video-server-test OK\n";
}
