// Native systemd generator and boot-profile staging helper. All paths are
// fixed at runtime; only test/diagnostic generator mode takes an output path.
#include "demo-profile-store.hpp"
#include "demo-shared-mutex.hpp"
#include <iostream>
#include <sys/stat.h>

namespace {
using namespace demo_profiles;
constexpr const char *kStageDirectory="/run/auto-apps-config";
constexpr const char *kQmMarker="/etc/auto-apps/qm-partition";
const char *units[]={"qm.service","engine.service","multimedia.service","sensors.service"};
std::string cpus(std::uint32_t mask) {
    std::string result;
    for(unsigned i=0;i<32;++i) if(mask&(std::uint32_t(1)<<i)) {
        if(!result.empty()) result+=' ';
        result+=std::to_string(i);
    }
    return result;
}
bool generate(const Config &c,const std::string &directory,bool qm) {
    for(unsigned t=0;t<4;++t) {
        if(qm && t!=2) continue;
        std::string dir=directory+'/'+units[t]+".d";
        if(mkdir(dir.c_str(),0755)!=0&&errno!=EEXIST) return false;
        std::ofstream out(dir+"/90-auto-apps-profile.conf",std::ios::trunc);
        auto v=c.values[t];
        out << "[Service]\nMemoryMax=" << (t==0?std::to_string(v[0])+"%":v[0]?std::to_string(v[0])+"M":"infinity")
            << "\nCPUWeight=" << (v[1]?std::to_string(v[1]):"idle") << "\nAllowedCPUs=\n";
        if(v[2]) out<<"AllowedCPUs="<<cpus(v[2])<<'\n';
        out.close(); if(!out) return false;
    }
    return true;
}
bool load_boot(Config &c,bool qm) {
    // In QM the staged, read-only host profile is mandatory. In Root the
    // generator also runs before the staging service, so read canonical
    // defaults on first boot and the frozen copy on subsequent reloads.
    struct stat stage{};
    if(qm || stat(kStageDirectory,&stage)==0) return read(kActive,c);
    if(errno!=ENOENT) return false;
    int fd=open(kDirectory,O_DIRECTORY|O_NOFOLLOW|O_RDONLY|O_CLOEXEC);
    bool ok=secure_directory(fd)&&read_at(fd,"defaults",c); if(fd>=0)close(fd);return ok;
}
bool stage() {
    // A boot snapshot never changes while the system is running. Re-running
    // the oneshot must not activate saved defaults ahead of a reboot.
    Config c;
    struct stat st{};
    if(lstat(kActive,&st)==0) return S_ISREG(st.st_mode) && read(kActive,c);
    if(errno!=ENOENT) return false;
    int source=open(kDirectory,O_DIRECTORY|O_NOFOLLOW|O_RDONLY|O_CLOEXEC);
    const bool loaded=secure_directory(source)&&read_at(source,"defaults",c);
    if(source>=0)close(source);
    if(!loaded)return false;
    if(mkdir(kStageDirectory,0755)!=0&&errno!=EEXIST) return false;
    int dir=open(kStageDirectory,O_DIRECTORY|O_NOFOLLOW|O_RDONLY|O_CLOEXEC);
    bool ok=secure_directory(dir)&&write_at(dir,"defaults",c,0644);
    if(dir>=0)close(dir);
    return ok;
}
}
int main(int argc,char **argv) {
    bool ok=false;
    if(argc==2&&std::string(argv[1])=="stage") ok=stage();
    else if(argc==2&&std::string(argv[1])=="init-shared-mutex") {
        // Root-only boot initialization. QM may neither create nor replace it.
        if(geteuid()==0 && access(kQmMarker,F_OK)!=0 &&
           (mkdir(demo_mutex::kDirectory,0755)==0 || errno==EEXIST)) {
            int dir=open(demo_mutex::kDirectory,O_DIRECTORY|O_NOFOLLOW|O_RDONLY|O_CLOEXEC);
            ok=secure_directory(dir)&&demo_mutex::initialize();
            if(dir>=0)close(dir);
        }
    }
    else if(argc==2&&std::string(argv[1])=="verify") {
        Config active_config, defaults;
        ok=read(kActive,active_config)&&read(kDefaults,defaults)&&serialize(active_config)==serialize(defaults);
    } else if(argc==3&&std::string(argv[1])=="get") {
        Config c;
        if(read(kActive,c)) for(auto &f:fields(c)) if(f.first==argv[2]) {std::cout<<*f.second<<"\n";ok=true;break;}
    } else if(argc==4) {
        Config c; bool qm=access(kQmMarker,F_OK)==0;
        ok=load_boot(c,qm)&&generate(c,argv[1],qm);
    } else if(argc==5&&std::string(argv[1])=="--generate") {
        Config c; std::string scope=argv[4];
        ok=(scope=="root"||scope=="qm")&&read(argv[2],c)&&generate(c,argv[3],scope=="qm");
    }
    if(!ok) std::cerr<<"AUTO-APPS CONFIG: invalid profile or failed to stage/generate configuration\n";
    return ok?0:1;
}
