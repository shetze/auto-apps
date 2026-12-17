#include "mm-slide-renderer.hpp"
#include <boost/json/src.hpp> // header-only implementation in this TU, no new shared library
#include <algorithm>
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <iomanip>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <sys/stat.h>
#include <unistd.h>
namespace mm_slide {
namespace j=boost::json;
namespace {
constexpr unsigned kFileMax=65536;
void require(bool ok,const char *msg){if(!ok)throw std::runtime_error(msg);}
std::string text(const j::value &v,unsigned max=240){
    require(v.is_string(),"expected text");const auto &s=v.as_string();require(s.size()<=max,"text too long");
    std::string result(s.data(),s.size());for(unsigned char c:result)require(c>=32&&c<=126,"non-printable or non-ASCII text");return result;
}
std::string field(const j::object &o,const char *key,unsigned max=240){return text(o.at(key),max);}
std::string optional(const j::object &o,const char *key,const std::string &fallback={}){auto v=o.if_contains(key);return v?text(*v):fallback;}
unsigned integer(const j::object &o,const char *key,unsigned min,unsigned max){auto &v=o.at(key);require(v.is_int64()||v.is_uint64(),"expected integer");auto n=v.is_int64()?std::uint64_t(v.as_int64()):v.as_uint64();require(n>=min&&n<=max,"integer out of bounds");return unsigned(n);}
j::object document(const std::string &doc,const Request &r){
    require(doc.size()<=kFileMax,"document too large");auto parsed=j::parse(doc);require(parsed.is_object(),"expected slide object");auto o=std::move(parsed.as_object());
    require(integer(o,"schema_version",1,1)==1&&field(o,"id",kMaxId)==r.id,"schema/id mismatch");field(o,"title",150);return o;
}
struct Canvas {
    mm_stream::Frame frame;
    Canvas(std::uint64_t token,unsigned w,unsigned h){frame.session=token;frame.sequence=1;frame.control_serial=1;frame.width=frame.max_width=w;frame.height=frame.max_height=h;frame.fps=1;frame.cells.resize(w*h);}
    void line(unsigned x,unsigned y,unsigned w,const std::string &s,unsigned fg=16,unsigned bg=16){
        require(y<frame.height&&x+w<=frame.width,"layout outside canvas");
        // Never silently drop important content: fit text with an explicit marker.
        auto value=s;if(value.size()>w){require(w>=3,"column too narrow");value=value.substr(0,w-3)+"...";}
        for(unsigned i=0;i<value.size();++i)frame.cells[y*frame.width+x+i]={static_cast<unsigned char>(value[i]),static_cast<std::uint8_t>(fg),static_cast<std::uint8_t>(bg)};
    }
    void wrap(unsigned x,unsigned &y,unsigned w,unsigned end,const std::string &s,unsigned color=16){
        std::istringstream in(s);std::string word,buffer;while(in>>word){require(word.size()<=w,"word too wide");if(!buffer.empty()&&buffer.size()+1+word.size()>w){require(y<end,"text overflows layout");line(x,y++,w,buffer,color);buffer.clear();}if(!buffer.empty())buffer+=' ';buffer+=word;}
        if(!buffer.empty()){require(y<end,"text overflows layout");line(x,y++,w,buffer,color);}
    }
};
std::string decimal(double n){std::ostringstream o;o.imbue(std::locale::classic());o<<std::fixed<<std::setprecision(1)<<n;return o.str();}
std::string value(const measurement::Record &r,const std::string &key,const std::string &missing){
    if(key=="label")return r.label.empty()?"Cell-"+std::to_string(r.cell):r.label;
    if(key=="state")return measurement::state_name(r.state);
    if(key=="cell")return std::to_string(r.cell);
    if(key=="generation")return std::to_string(r.generation);
    if(key=="duration_seconds")return decimal(r.elapsed_ms/1000.0);
    if(key=="requested_seconds")return decimal(r.requested_ms/1000.0);
    auto node_index=[](const std::string &n)->unsigned{if(n=="qm")return 0;if(n=="engine")return 1;if(n=="multimedia")return 2;if(n=="sensors")return 3;throw std::runtime_error("unknown node");};
    const auto a=key.find('.'),b=a==std::string::npos?a:key.find('.',a+1);require(a!=std::string::npos&&b!=std::string::npos,"unknown binding");
    const auto kind=key.substr(0,a),name=key.substr(b+1);const auto node=node_index(key.substr(a+1,b-a-1));
    if(kind=="configuration"){
        using K=controller::Knob;K knob;
        if(name=="cpu_weight")knob=K::CpuWeight;else if(name=="affinity")knob=K::Affinity;else if(name=="memory_max")knob=K::MemoryMax;else if(name=="cpu_ms")knob=K::DemoCpu;else if(name=="ram_mib")knob=K::DemoRam;else if(name=="demo_mutex")knob=K::DemoMutex;else if(name=="shared_mutex")knob=K::SharedMutex;else if(name=="rt_priority")knob=K::RtPriority;else throw std::runtime_error("unknown configuration binding");
        const auto i=controller::index(knob);const auto &n=r.configuration.nodes[node];if(i>=controller::knob_count(node)||n.statuses[i]!=controller::Status::Ok)return missing;
        auto v=n.values[i];if(knob==K::CpuWeight&&v==0)return "idle";if(knob==K::SharedMutex)return v==0?"OFF":v==1?"BLOCKING":"TIMED";return std::to_string(v);
    }
    require(kind=="metrics","unknown binding namespace");const auto &m=r.metrics[node];const auto &n=r.configuration.nodes[node];
    auto u=[&](std::uint32_t x){return x==measurement::kMissing?missing:std::to_string(x);};
    if(name=="samples")return m.samples?std::to_string(m.samples):missing;
    if(name=="cpu_mean")return m.cpu_mean==measurement::kMissing?missing:decimal(m.cpu_mean/100.0);
    if(name=="work_misses")return u(m.work);if(name=="cycle_misses")return u(m.cycle);if(name=="skipped")return u(m.skipped);
    if(name=="max_work_ms")return u(m.max_work_ms);if(name=="max_cycle_ms")return u(m.max_cycle_ms);if(name=="max_off_ms")return u(m.max_off_ms);
    if(name=="mutex_contentions")return u(m.mutex_contentions);if(name=="mutex_timeouts")return u(m.mutex_timeouts);if(name=="mutex_recoveries")return u(m.mutex_recoveries);if(name=="mutex_errors")return u(m.mutex_errors);
    if(name=="mutex_max_wait_ms")return u(m.mutex_max_wait_ms);if(name=="mutex_max_hold_ms")return u(m.mutex_max_hold_ms);
    if(name=="ram_peak_mib")return m.ram_peak==measurement::kMissing64?missing:decimal(m.ram_peak/1048576.0);
    if(name=="period_ms")return n.cpu.window_valid?u(n.cpu.period_ms):missing;if(name=="deadline_ms")return n.cpu.window_valid?u(n.cpu.deadline_ms):missing;
    throw std::runtime_error("unknown metric binding");
}
}
std::string slide_directory(){
#ifdef MM_DEFAULT_SLIDE_DIR
    return MM_DEFAULT_SLIDE_DIR;
#else
    return "/usr/share/auto-apps/slides";
#endif
}
std::vector<std::string> catalog(const std::string &directory){
    std::vector<std::string> names;DIR *dir=opendir(directory.c_str());if(!dir)throw std::runtime_error("slide directory unavailable");
    while(auto *entry=readdir(dir)){std::string n=entry->d_name;if(n.size()>5&&n.substr(n.size()-5)==".json"){n.resize(n.size()-5);if(n!="schema"&&id_ok(n))names.push_back(n);}if(names.size()>mm_stream::kMaxEntries){closedir(dir);throw std::runtime_error("slide catalog too large");}}
    closedir(dir);std::sort(names.begin(),names.end());return names;
}
std::string load(const std::string &directory,const std::string &id){
    require(id_ok(id),"invalid id");const auto path=directory+"/"+id+".json";int fd=open(path.c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    if(fd<0)throw std::runtime_error("slide not found or unreadable");struct stat st{};if(fstat(fd,&st)||!S_ISREG(st.st_mode)||st.st_size>kFileMax){close(fd);throw std::runtime_error("invalid slide file");}
    std::string data;char buf[4096];ssize_t n;while((n=read(fd,buf,sizeof(buf)))>0){if(data.size()+std::size_t(n)>kFileMax){close(fd);throw std::runtime_error("slide too large");}data.append(buf,n);}close(fd);require(n==0,"slide read failed");return data;
}
bool needs_measurements(const std::string &doc,const Request &request){
    auto o=document(doc,request);bool dynamic=optional(o,"data_source")=="measurements";
    require(dynamic==!request.cells.empty(),"measurement cells do not match template");require(!dynamic||field(o,"layout")=="table","unsupported dynamic layout");return dynamic;
}
mm_stream::Frame render(const std::string &doc,const Request &r,const std::vector<measurement::Record> &records){
    require(valid(r)&&!r.catalog,"invalid slide request");auto o=document(doc,r);const bool dynamic=needs_measurements(doc,r);
    require(records.size()==r.cells.size(),"measurement count mismatch");for(unsigned i=0;i<records.size();++i)require(records[i].cell==r.cells[i].cell&&(!r.cells[i].generation||records[i].generation==r.cells[i].generation),"measurement generation mismatch");
    auto layout=field(o,"layout");unsigned width=96,height=22;
    if(layout=="table"){require(dynamic,"table requires measurement data");width=std::max(96u,32u+20u*unsigned(records.size()));auto &rows=o.at("rows").as_array();require(rows.size()>=1&&rows.size()<=28,"table row count");height=std::max(22u,8u+unsigned(rows.size()));}
    Canvas c(r.token,width,height);c.line(2,0,width-4,"AUTO APPS / PRESENTATION",8);c.line(2,2,width-4,field(o,"title",150),14);
    if(layout=="table"){
        const auto missing=optional(o,"missing_value","--"),invalid=optional(o,"invalid_value","INVALID");require(missing.size()<=16&&invalid.size()<=16,"invalid missing/invalid marker");
        const auto &rows=o.at("rows").as_array();unsigned col=(width-32)/records.size(),y=7;
        for(unsigned i=0;i<records.size();++i){const auto &rec=records[i];unsigned x=31+i*col;c.line(x,4,col-1,value(rec,optional(o,"column_header","label"),missing),14);c.line(x,5,col-1,measurement::state_name(rec.state),rec.state==measurement::State::Valid?10:12);}
        for(const auto &row:rows){const auto &obj=row.as_object();auto binding=field(obj,"binding",100);c.line(2,y,28,field(obj,"label",80),8);
            for(unsigned i=0;i<records.size();++i){const auto &rec=records[i];auto v=value(rec,binding,missing); // validate binding even for invalid cells
                if(rec.state!=measurement::State::Valid)v=rec.state==measurement::State::Empty?missing:invalid;
                const bool warn=optional(obj,"highlight")=="nonzero"&&v!=missing&&v!=invalid&&v!="0"&&v!="0.0";
                c.line(31+i*col,y,col-1,v,warn?12:16);}++y;}
        c.line(2,height-1,width-4,"Observed values; -- = unavailable. Invalid measurements are not compared.",8);
    }else if(layout=="title"){
        unsigned y=6;c.wrap(2,y,width-4,18,field(o,"body",600));
    }else if(layout=="canvas"){
        const auto &lines=o.at("lines").as_array();require(lines.size()<=16,"too many canvas lines");unsigned y=4;for(const auto &line:lines){auto t=text(line,92);c.line(2,y++,width-4,t);}
    }else{
        require(layout=="columns"||layout=="flow"||layout=="architecture"||layout=="timeline","unsupported slide layout");
        const auto &panels=o.at("elements").as_array();require(!panels.empty()&&panels.size()<=4,"invalid panel count");
        unsigned w=(width-4-3*(panels.size()-1))/panels.size();for(unsigned i=0;i<panels.size();++i){unsigned x=2+i*(w+3);const auto &panel=panels[i].as_object();
            c.line(x,5,w,std::string(w,'-'),8);c.line(x,6,w,field(panel,"title",60),14);unsigned y=8;
            const auto &lines=panel.at("lines").as_array();
            require(lines.size()<=6,"too many panel lines");
            const auto target=panel.if_contains("arrow_line")?
                integer(panel,"arrow_line",1,lines.size()):0;
            unsigned arrow_y=10, row=0;
            for(const auto &line:lines){
                if(++row==target) arrow_y=y;
                c.wrap(x,y,w,16,text(line,180));
                ++y;
            }
            c.line(x,16,w,std::string(w,'-'),8);
            if(i && (layout=="flow"||layout=="timeline")) c.line(x-3,arrow_y,3," ->",14);
        }
        unsigned y=18;c.line(2,y++,width-4,"KEY POINT",14);c.wrap(2,y,width-4,height,field(o,"takeaway",240));
    }
    return std::move(c.frame);
}
} // namespace mm_slide
