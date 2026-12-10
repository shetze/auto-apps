#pragma once

#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>
#include <utility>
#include "sensors-protocol.hpp" // endian helpers only

namespace mm_stream {
using Bytes = sensors::Bytes;
using sensors::append_u16; using sensors::append_u32;
using sensors::read_u16; using sensors::read_u32; using sensors::magic_matches;
constexpr int kMinimumColumns = 100, kMinimumRows = 30;
constexpr std::size_t kMaxEntries = 512, kMaxName = 255, kMaxCells = 256 * 512;
constexpr std::uint16_t kMaxDimension = 4096;
constexpr std::size_t kMaxCatalogBytes = 128 * 1024;
constexpr std::size_t kFrameHeader = 29;
inline void append_u64(Bytes &b, std::uint64_t v) { append_u32(b, v >> 32); append_u32(b, v); }
inline std::uint64_t read_u64(const std::uint8_t *p) { return (std::uint64_t(read_u32(p)) << 32) | read_u32(p+4); }
inline bool newer(std::uint32_t a, std::uint32_t b) { return a != b && std::uint32_t(a-b) < 0x80000000u; }
inline bool valid_name(const std::string &name) {
    if (name.empty() || name.size() > kMaxName || name == "." || name == "..") return false;
    for (unsigned char c : name) if (c < 32 || c == 127 || c == '/' || c == '\\') return false;
    return true;
}
enum class Action : std::uint8_t { List=0, Start=1, Run=2, Pause=3, Stop=4 };
enum class State : std::uint8_t { Idle=0, Loading=1, Playing=2, Paused=3, Error=4 };
struct Command { std::uint64_t session=0; std::uint32_t serial=0; Action action=Action::List; std::string name; };
struct Status { std::uint64_t session=0; std::uint32_t serial=0; State state=State::Idle; };
struct Entry { std::string name; bool directory=false; };
struct Catalog { std::uint64_t session=0; std::uint32_t serial=0; bool ok=false; std::vector<Entry> entries; };
// Glyph 0 is the continuation of a fullwidth character. Colours use libcaca's
// 0..15 ANSI order, 16=default, 17=transparent (rendered as default).
struct Cell { std::uint32_t glyph=32; std::uint8_t fg=16, bg=16; };
struct Frame {
    std::uint64_t session=0; std::uint32_t sequence=0, control_serial=0;
    std::uint16_t width=0, height=0, max_width=0, max_height=0;
    std::uint8_t fps=10; std::vector<Cell> cells;
};
inline bool valid_command(const Command &c) {
    return c.session != 0 && c.action <= Action::Stop &&
        (c.action == Action::Start ? valid_name(c.name) : c.name.empty());
}
inline Bytes encode(const Command &c) {
    if (!valid_command(c)) return {};
    Bytes b{'V','C','T','1'}; append_u64(b,c.session); append_u32(b,c.serial);
    b.push_back(static_cast<std::uint8_t>(c.action)); append_u16(b,c.name.size());
    b.insert(b.end(),c.name.begin(),c.name.end()); return b;
}
inline bool decode(const std::uint8_t *p,std::size_t n,Command &out) {
    if (!magic_matches(p,n,'V','C','T','1') || n<19 || n!=19u+read_u16(p+17)) return false;
    Command c{read_u64(p+4),read_u32(p+12),static_cast<Action>(p[16]),std::string(reinterpret_cast<const char*>(p+19),n-19)};
    if (!valid_command(c)) return false;
    out=std::move(c); return true;
}
inline Bytes encode(const Status &s) {
    if (!s.session || s.state>State::Error) return {};
    Bytes b{'V','S','T','1'}; append_u64(b,s.session); append_u32(b,s.serial); b.push_back(static_cast<std::uint8_t>(s.state)); return b;
}
inline bool decode(const std::uint8_t *p,std::size_t n,Status &out) {
    if (n!=17 || !magic_matches(p,n,'V','S','T','1') || !read_u64(p+4) || p[16]>4) return false;
    out={read_u64(p+4),read_u32(p+12),static_cast<State>(p[16])}; return true;
}
inline Bytes encode(const Catalog &c) {
    if (!c.session || c.entries.size()>kMaxEntries || (!c.ok && !c.entries.empty())) return {};
    Bytes b{'V','L','S','1'}; append_u64(b,c.session); append_u32(b,c.serial); b.push_back(c.ok?1:0); append_u16(b,c.entries.size());
    for (const auto &e:c.entries) {
        if (!valid_name(e.name) || b.size()+3+e.name.size()>kMaxCatalogBytes) return {};
        b.push_back(e.directory?1:0); append_u16(b,e.name.size()); b.insert(b.end(),e.name.begin(),e.name.end());
    }
    return b;
}
inline bool decode(const std::uint8_t *p,std::size_t n,Catalog &out) {
    if (!magic_matches(p,n,'V','L','S','1') || n<19 || n>kMaxCatalogBytes || !read_u64(p+4) || p[16]>1) return false;
    const auto count=read_u16(p+17);
    if (count>kMaxEntries || (!p[16] && count)) return false;
    Catalog c{read_u64(p+4),read_u32(p+12),p[16]!=0,{}};
    std::size_t pos=19;
    for (unsigned i=0;i<count;++i) {
        if (n-pos<3 || p[pos]>1) return false;
        const auto len=read_u16(p+pos+1);
        if (len>n-pos-3) return false;
        Entry e{std::string(reinterpret_cast<const char*>(p+pos+3),len),p[pos]!=0};
        if (!valid_name(e.name)) return false;
        c.entries.push_back(std::move(e)); pos+=3+len;
    }
    if (pos!=n) return false;
    out=std::move(c); return true;
}
inline bool valid_glyph(std::uint32_t cp) {
    return cp==0 || (cp>=32 && cp<=0x10ffff && !(cp>=0x7f && cp<=0x9f) && !(cp>=0xd800 && cp<=0xdfff));
}
inline bool valid_geometry(const Frame &f) {
    return f.session && f.width && f.height && f.max_width>=f.width && f.max_height>=f.height &&
           f.max_width<=kMaxDimension && f.max_height<=kMaxDimension && f.fps>=1 && f.fps<=60 &&
           std::size_t(f.width)*f.height<=kMaxCells;
}
inline Bytes encode(const Frame &f) {
    if (!valid_geometry(f) || f.cells.size()!=std::size_t(f.width)*f.height) return {};
    Bytes b{'V','F','R','1'}; b.reserve(kFrameHeader+6*f.cells.size());
    append_u64(b,f.session); append_u32(b,f.sequence); append_u16(b,f.width); append_u16(b,f.height);
    append_u16(b,f.max_width); append_u16(b,f.max_height); b.push_back(f.fps); append_u32(b,f.control_serial);
    for (const auto &c:f.cells) {
        if (!valid_glyph(c.glyph)||c.fg>17||c.bg>17) return {};
        append_u32(b,c.glyph); b.push_back(c.fg); b.push_back(c.bg);
    }
    return b;
}
inline bool decode(const std::uint8_t *p,std::size_t n,Frame &out) {
    if (!magic_matches(p,n,'V','F','R','1') || n<kFrameHeader) return false;
    Frame f; f.session=read_u64(p+4); f.sequence=read_u32(p+12); f.width=read_u16(p+16); f.height=read_u16(p+18);
    f.max_width=read_u16(p+20); f.max_height=read_u16(p+22); f.fps=p[24]; f.control_serial=read_u32(p+25);
    if (!valid_geometry(f) || n!=kFrameHeader+6*std::size_t(f.width)*f.height) return false;
    f.cells.reserve(std::size_t(f.width)*f.height);
    for (std::size_t i=kFrameHeader;i<n;i+=6) {
        Cell c{read_u32(p+i),p[i+4],p[i+5]};
        if (!valid_glyph(c.glyph)||c.fg>17||c.bg>17) return false;
        f.cells.push_back(c);
    }
    out=std::move(f); return true;
}
} // namespace mm_stream
