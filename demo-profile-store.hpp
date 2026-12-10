#pragma once
// Root-native storage only. A trusted, fixed directory and bounded file
// names; no arbitrary paths, symlink following, shell or executable payload.
#include "demo-profiles.hpp"
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace demo_profiles {
inline bool secure_directory(int fd) {
    struct stat s{};
    return fd>=0 && fstat(fd,&s)==0 && S_ISDIR(s.st_mode) && s.st_uid==0 && !(s.st_mode&0022);
}
inline bool read_at(int dir,const std::string &name,Config &c) {
    if(!valid_name(name)) return false;
    int fd=openat(dir,name.c_str(),O_RDONLY|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC);
    if(fd<0) return false;
    struct stat s{}; bool ok=fstat(fd,&s)==0 && S_ISREG(s.st_mode) && s.st_uid==0 && !(s.st_mode&0022) && s.st_size>0 && s.st_size<=static_cast<off_t>(kMaxFile);
    std::string text; char buf[512];
    while(ok) {
        ssize_t n=::read(fd,buf,sizeof buf);
        if(n<0 && errno==EINTR) continue;
        if(n<0) { ok=false; break; }
        if(!n) break;
        text.append(buf,static_cast<std::size_t>(n)); if(text.size()>kMaxFile) ok=false;
    }
    close(fd); return ok && parse(text,c);
}
inline bool write_at(int dir,const std::string &name,const Config &c,mode_t mode=0600) {
    if(!valid_name(name)||!c.valid()) return false;
    struct stat old{};
    if(fstatat(dir,name.c_str(),&old,AT_SYMLINK_NOFOLLOW)==0) {
        if(!S_ISREG(old.st_mode)||old.st_uid!=0||(old.st_mode&0022)) return false;
    } else if(errno!=ENOENT) return false;
    // Native helper is serial. O_EXCL and O_NOFOLLOW still protect an
    // interrupted write or a pre-existing unexpected directory entry.
    std::string tmp; int fd=-1;
    for(unsigned i=0;i<100&&fd<0;++i) {
        tmp=".profile-tmp-"+std::to_string(getpid())+"-"+std::to_string(i);
        fd=openat(dir,tmp.c_str(),O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC|O_WRONLY,0600);
        if(fd<0&&errno!=EEXIST) return false;
    }
    if(fd<0) return false;
    auto text=serialize(c); std::size_t pos=0; bool ok=fchmod(fd,mode)==0;
    while(ok && pos<text.size()) {
        auto n=write(fd,text.data()+pos,text.size()-pos);
        if(n<0&&errno==EINTR) continue;
        if(n<=0) {ok=false;break;} pos+=static_cast<std::size_t>(n);
    }
    if(ok) ok=fsync(fd)==0;
    if(close(fd)!=0) ok=false;
    if(ok) ok=renameat(dir,tmp.c_str(),dir,name.c_str())==0;
    if(ok) ok=fsync(dir)==0;
    if(!ok) unlinkat(dir,tmp.c_str(),0);
    return ok;
}
inline bool names_at(int fd,std::vector<std::string> &names) {
    int scan=openat(fd,".",O_DIRECTORY|O_RDONLY|O_CLOEXEC);
    if(scan<0) return false;
    DIR *d=fdopendir(scan); if(!d){close(scan);return false;}
    std::vector<std::string> result; bool ok=true;
    for(;;) {
        errno=0; auto *entry=readdir(d);
        if(!entry) {if(errno) ok=false;break;}
        std::string name(entry->d_name); Config c;
        if(valid_name(name)&&read_at(fd,name,c)) {
            if(result.size()>=kMaxProfiles){ok=false;break;} result.push_back(name);
        }
    }
    closedir(d); std::sort(result.begin(),result.end());
    if(ok) names=std::move(result);
    return ok;
}
inline Packet storage(Packet request,const char *directory=kDirectory) {
    Packet reply=request; reply.data.clear(); reply.status=Status::Invalid;
    if(request.status!=Status::Pending || (request.op!=Operation::Save&&!request.data.empty()) ||
       (request.op==Operation::List?!request.name.empty():!valid_name(request.name))) return reply;
    int fd=open(directory,O_DIRECTORY|O_NOFOLLOW|O_RDONLY|O_CLOEXEC);
    if(!secure_directory(fd)) {if(fd>=0)close(fd);reply.status=Status::Failed;return reply;}
    reply.status=Status::Failed; Config c;
    switch(request.op) {
    case Operation::List: {
        std::vector<std::string> names;
        if(names_at(fd,names)){for(auto &name:names)reply.data+=name+'\n';reply.status=Status::Ok;} break;
    }
    case Operation::Load:
        if(read_at(fd,request.name,c)){reply.data=serialize(c);reply.status=Status::Ok;}break;
    case Operation::Save: {
        std::vector<std::string> names;
        if(!parse(request.data,c)) reply.status=Status::Invalid;
        else if(names_at(fd,names) && (names.size()<kMaxProfiles || std::find(names.begin(),names.end(),request.name)!=names.end()) &&
                write_at(fd,request.name,c)) reply.status=Status::Ok;
        break;
    }
    }
    close(fd);return reply;
}
} // namespace demo_profiles
