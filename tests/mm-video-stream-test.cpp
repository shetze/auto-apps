#include "mm-video-client.hpp"
#include <cassert>
#include <iostream>
using namespace mm_stream;
using namespace std::chrono;

int main() {
    Command start{0x123456789abcdef0ULL,42,Action::Start,"street.ansi"}, decoded;
    auto bytes=encode(start);
    assert(bytes.size()==19+start.name.size());
    assert(bytes[0]=='V' && bytes[4]==0x12 && bytes[11]==0xf0 && bytes[15]==42);
    assert(decode(bytes.data(),bytes.size(),decoded) && decoded.session==start.session && decoded.name==start.name);
    assert(!decode(bytes.data(),bytes.size()-1,decoded));
    bytes[16]=255; assert(!decode(bytes.data(),bytes.size(),decoded));
    assert(encode(Command{1,1,Action::Start,"../escape"}).empty());
    assert(encode(Command{1,1,Action::Start,"a/b"}).empty());
    assert(encode(Command{1,1,Action::Run,"bad"}).empty());
    Catalog catalog{start.session,1,true,{{"city.ansi",false},{"frames",true}}}, cat;
    bytes=encode(catalog);
    assert(decode(bytes.data(),bytes.size(),cat) && cat.entries.size()==2 && cat.entries[1].directory);
    bytes.push_back(0); assert(!decode(bytes.data(),bytes.size(),cat));
    Status status{start.session,1,State::Playing}, result;
    bytes=encode(status); assert(bytes.size()==17 && decode(bytes.data(),bytes.size(),result) && result.state==State::Playing);
    Frame frame; frame.session=start.session; frame.sequence=10; frame.width=2; frame.height=1;
    frame.max_width=4; frame.max_height=3; frame.fps=10; frame.cells={{0x754c,12,16},{0,12,16}};
    bytes=encode(frame); Frame parsed;
    assert(bytes.size()==29+12 && decode(bytes.data(),bytes.size(),parsed));
    assert(parsed.cells[0].glyph==0x754c && parsed.cells[1].glyph==0 && parsed.cells[0].bg==16);
    bytes[29]=0xff; assert(!decode(bytes.data(),bytes.size(),parsed));
    frame.cells[0].glyph=27; assert(encode(frame).empty()); frame.cells[0].glyph=65;
    frame.fps=0; assert(encode(frame).empty()); frame.fps=10;
    assert(newer(0,0xffffffffu) && !newer(9,10));

    Inbox inbox; std::vector<Command> sent;
    Player player(inbox,[&](const Command &c){sent.push_back(c);});
    player.browse(); assert(sent.back().action==Action::List);
    const auto list=sent.back();
    auto now=Clock::now();
    inbox.receive(Catalog{list.session+1,list.serial,true,{{"old.ansi",false}}});
    assert(!player.poll(now,true) && player.entries().empty());
    inbox.receive(Catalog{list.session,list.serial,true,{{"city.ansi",false},{"frames",true}}});
    assert(player.poll(now,true) && player.entries().size()==2);
    player.move(20); assert(player.selection()==1); player.move(-20); assert(player.selection()==0);
    player.select(now); const auto play=sent.back();
    assert(play.action==Action::Start && play.name=="city.ansi" && player.playing());
    inbox.receive(Status{play.session,play.serial,State::Loading});
    player.poll(now,true);
    frame.session=play.session; frame.sequence=1; frame.control_serial=play.serial;
    inbox.receive(frame,now); frame.sequence=3; inbox.receive(frame,now); frame.sequence=2; inbox.receive(frame,now);
    assert(player.poll(now,true) && player.frame()->sequence==3);
    assert(player.poll(now+milliseconds(501),true) && !player.frame());
    assert(player.message().find("STALLED")!=std::string::npos);
    frame.sequence=4; inbox.receive(frame,now+milliseconds(600));
    assert(player.poll(now+milliseconds(600),true) && player.frame()->sequence==4);
    player.pause(now+milliseconds(700)); assert(sent.back().action==Action::Pause && !player.frame());
    frame.sequence=5; inbox.receive(frame,now+milliseconds(710)); player.poll(now+milliseconds(710),true); assert(!player.frame());
    player.resume(now+milliseconds(800)); assert(sent.back().action==Action::Run);
    frame.sequence=6; inbox.receive(frame,now+milliseconds(850));
    assert(!player.poll(now+milliseconds(850),true) && !player.frame()); // pre-resume frame
    frame.sequence=7; frame.control_serial=sent.back().serial;
    inbox.receive(frame,now+milliseconds(900)); assert(player.poll(now+milliseconds(900),true) && player.frame());
    player.poll(now+milliseconds(1801),true); assert(sent.back().action==Action::Run);
    player.stop(); assert(sent.back().action==Action::Stop && !player.playing());
    player.select(now+seconds(2)); const auto replacement=sent.back(); assert(replacement.session!=play.session);
    frame.session=play.session; frame.sequence=100; inbox.receive(frame,now+seconds(2));
    assert(!player.poll(now+seconds(2),true) && !player.frame());
    inbox.receive(Status{replacement.session,replacement.serial,State::Error});
    assert(player.poll(now+seconds(2),true) && !player.playing());
    player.select(now+seconds(3)); assert(player.poll(now+seconds(3),false) && !player.playing());
    std::cout<<"mm-video-stream-test OK\n";
}
