#pragma once
#include "controller-measurement-protocol.hpp"
#include "mm-video-protocol.hpp"
#include <cctype>
namespace mm_slide {
using measurement::Ref; using mm_stream::Bytes;
constexpr unsigned kMaxId=48;
inline bool id_ok(const std::string &id){
    if(id.empty()||id.size()>kMaxId)return false;
    for(unsigned char c:id)if(!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-'||c=='_'))return false;
    return (id[0]>='a'&&id[0]<='z')||(id[0]>='0'&&id[0]<='9');
}
struct Request {std::uint64_t token=0; std::string id; std::vector<Ref> cells; bool catalog=false;};
inline bool valid(const Request &r){
    if(!r.token||r.cells.size()>measurement::kCells||(r.catalog?(!r.id.empty()||!r.cells.empty()):!id_ok(r.id)))return false;
    unsigned seen=0;for(auto c:r.cells){if(c.cell>=measurement::kCells||(seen&(1u<<c.cell)))return false;seen|=1u<<c.cell;}return true;
}
inline Bytes encode(const Request &r){
    if(!valid(r))return {};Bytes b{'S','L','Q','1'};mm_stream::append_u64(b,r.token);b.push_back(r.catalog?1:0);b.push_back(r.id.size());b.push_back(r.cells.size());
    b.insert(b.end(),r.id.begin(),r.id.end());for(auto c:r.cells){b.push_back(c.cell);mm_stream::append_u64(b,c.generation);}return b;
}
inline bool decode(const std::uint8_t *p,std::size_t n,Request &out){
    if(!p||n<15||!mm_stream::magic_matches(p,n,'S','L','Q','1')||p[12]>1||p[13]>kMaxId||p[14]>measurement::kCells||n!=15u+p[13]+9u*p[14])return false;
    Request r;r.token=mm_stream::read_u64(p+4);r.catalog=p[12];r.id.assign(reinterpret_cast<const char*>(p+15),p[13]);
    for(unsigned i=0;i<p[14];++i){auto q=p+15+p[13]+9*i;r.cells.push_back({q[0],mm_stream::read_u64(q+1)});}if(!valid(r))return false;out=std::move(r);return true;
}
enum class Error:std::uint8_t { Invalid=1,Busy=2,NotFound=3,Template=4,Measurements=5,Timeout=6,Unavailable=7,Denied=8 };
struct Failure {std::uint64_t token=0; Error error=Error::Invalid;};
inline const char* error_name(Error e){switch(e){case Error::Invalid:return "invalid slide request";case Error::Busy:return "slide provider busy";case Error::NotFound:return "slide not found";case Error::Template:return "invalid slide template";case Error::Measurements:return "measurement data unavailable or generation changed";case Error::Timeout:return "slide request timed out";case Error::Unavailable:return "slide provider unavailable";case Error::Denied:return "slide request denied";}return "slide error";}
inline Bytes encode(Failure f){Bytes b{'S','L','E','1'};mm_stream::append_u64(b,f.token);b.push_back(static_cast<unsigned char>(f.error));return b;}
inline bool decode(const std::uint8_t *p,std::size_t n,Failure &f){if(!p||n!=13||!mm_stream::magic_matches(p,n,'S','L','E','1')||!mm_stream::read_u64(p+4)||p[12]<1||p[12]>8)return false;f={mm_stream::read_u64(p+4),static_cast<Error>(p[12])};return true;}
// CLI/script IDs are normalized to lower case; the on-wire namespace is strict.
inline bool action(const std::string &key,Request &r,bool &prefetch){
    prefetch=key.rfind("PREFETCH:SLIDE:",0)==0;const unsigned start=prefetch?15:6;
    if(!prefetch&&key.rfind("SLIDE:",0)!=0)return false;
    const auto colon=key.find(':',start);r={};r.id=key.substr(start,colon==std::string::npos?colon:colon-start);
    for(char &c:r.id)if(c>='A'&&c<='Z')c=char(c-'A'+'a');
    if(colon!=std::string::npos){unsigned seen=0;auto i=colon+1;while(i<key.size()){
        if(key[i]<'0'||key[i]>'9')return false;unsigned slot=unsigned(key[i++]-'0');if(seen&(1u<<slot))return false;seen|=1u<<slot;r.cells.push_back({slot,0});
        if(i==key.size())break;if(key[i++]!=','||i==key.size())return false;
    }if(r.cells.empty())return false;}
    r.token=1;bool ok=valid(r);r.token=0;return ok;
}
inline bool same(const Request &a,const Request &b){if(a.id!=b.id||a.cells.size()!=b.cells.size())return false;for(unsigned i=0;i<a.cells.size();++i)if(a.cells[i].cell!=b.cells[i].cell||a.cells[i].generation!=b.cells[i].generation)return false;return true;}
} // namespace mm_slide
