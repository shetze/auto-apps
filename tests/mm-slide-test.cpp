#ifdef NDEBUG
#undef NDEBUG // Keep checks active in RPM Release builds.
#endif
#include "mm-slide-client.hpp"
#include "mm-slide-server.hpp"
#include <cassert>
#include <future>
#include <iostream>
using namespace std::chrono_literals;
int main(int argc,char **argv){
    using namespace mm_slide;
    std::string dir=argc>1?argv[1]:"docs/presentation/slides";auto names=catalog(dir);assert(names.size()>=11);
    for(const auto &name:names){Request r{10,name,{}};std::vector<measurement::Record> records;
        if(name=="cpu-comparison"){for(unsigned i=0;i<10;++i){r.cells.push_back({i,100+i});measurement::Record c;c.cell=i;c.generation=100+i;c.state=i<2?measurement::State::Valid:measurement::State::Invalid;c.label="cell";c.metrics[1].work=12;records.push_back(c);}}
        auto bytes=encode(r);Request decoded;assert(decode(bytes.data(),bytes.size(),decoded)&&same(r,decoded));assert(!decode(bytes.data(),bytes.size()-1,decoded));
        auto frame=render(load(dir,name),r,records);auto wire=mm_stream::encode(frame);assert(!wire.empty());mm_stream::Frame unpacked;assert(mm_stream::decode(wire.data(),wire.size(),unpacked)&&unpacked.session==r.token&&unpacked.cells.size()==frame.cells.size());
        if(name=="cpu"){
            auto row=[&](unsigned y){
                std::string s;
                for(unsigned x=0;x<frame.width;++x) s+=char(frame.cells[y*frame.width+x].glyph);
                return s;
            };
            assert(row(8).find("->Engine CPU 1; MM CPU 0")!=std::string::npos);
            const auto weight=row(10);
            assert(weight.find("->QM CPUWeight 31")!=std::string::npos);
            assert(weight.find("->")==weight.rfind("->"));
        }
    }
    Request r;bool prefetch;assert(action("PREFETCH:SLIDE:cpu-comparison:0,1,2",r,prefetch)&&prefetch&&r.cells.size()==3);assert(!action("SLIDE:../bad",r,prefetch));assert(!action("SLIDE:cpu-comparison:0,0",r,prefetch));
    Server server(dir);server.start([&](const measurement::Request &q){measurement::Reply reply;reply.token=q.token;for(auto ref:q.cells){measurement::Record c;c.cell=ref.cell;c.generation=ref.generation?ref.generation:1;c.label="Demo";c.state=measurement::State::Valid;c.requested_ms=30000;c.elapsed_ms=30100;c.metrics[1].work=7;reply.records.push_back(c);}server.receive(std::move(reply));});
    std::promise<Bytes> p;auto future=p.get_future();assert(server.submit({42,"cpu-comparison",{{0,1}}},[&](Bytes b){p.set_value(std::move(b));}));assert(future.wait_for(2s)==std::future_status::ready);auto bytes=future.get();mm_stream::Frame frame;assert(mm_stream::decode(bytes.data(),bytes.size(),frame)&&frame.session==42);server.stop();
    Inbox inbox;Request sent;Client client(inbox,[&](const Request &q){sent=q;});auto now=Clock::now();assert(client.request({0,"parking",{}},true,now));auto f=render(load(dir,"parking"),sent,{});inbox.receive(f);assert(client.poll(now,true));assert(client.request({0,"parking",{}},false,now)&&client.frame());assert(!client.poll(now+60s,true)&&client.frame());
    client.clear();assert(client.request({0,"cpu",{}},false,now));inbox.receive(f);assert(!client.poll(now,true)&&!client.frame());inbox.receive(Failure{sent.token,Error::NotFound});assert(client.poll(now,true)&&!client.error().empty());
    std::cout<<"JSON slides, VFR1 frames, ordered cells, async server and static cache passed\n";
}
