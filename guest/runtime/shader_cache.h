// The desktop can reuse compiled code across boots of the same instance.
// Never take ownership of an existing path or follow guest symlinks.
#pragma once
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define HR_CACHE_NAME "hr-shader-cache"
#define HR_CACHE_DIR "/data/local/" HR_CACHE_NAME

static int hr_cache_ready(const char *root,uid_t uid,gid_t gid){
    const int flags=O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC;
    int fd=open(root,flags);
    if(fd<0)return 0;
    const char *parts[]={"data","local"};
    for(int i=0;i<2;i++){
        int next=openat(fd,parts[i],flags);
        close(fd);
        if(next<0)return 0;
        fd=next;
    }
    int made=mkdirat(fd,HR_CACHE_NAME,0700)==0;
    if(!made && errno!=EEXIST){close(fd);return 0;}
    int dir=openat(fd,HR_CACHE_NAME,flags);
    close(fd);
    if(dir<0)return 0;
    struct stat st;
    int ok=!fstat(dir,&st) && S_ISDIR(st.st_mode);
    if(ok && made){
        ok=st.st_uid==geteuid() && !fchmod(dir,0700) &&
           !fchown(dir,uid,gid) && !fstat(dir,&st);
    }
    close(dir);
    return ok && st.st_uid==uid && st.st_gid==gid && (st.st_mode&07777)==0700;
}

static int hr_desktop_cache(const char *root,const char *line,uid_t uid,gid_t gid){
    // program_environment() keeps the cache disabled on every failure path.
    if(strstr(line," hr.shadercache=0") || !hr_cache_ready(root,uid,gid))return 0;
    if(setenv("MESA_SHADER_CACHE_DIR",HR_CACHE_DIR,1) ||
       setenv("MESA_SHADER_CACHE_MAX_SIZE","256M",1))return 0;
    return !unsetenv("MESA_SHADER_CACHE_DISABLE");
}
