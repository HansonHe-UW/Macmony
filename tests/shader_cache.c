// Exercise the cache policy without a VM. Operate only under a new test directory.
#include "shader_cache.h"
#include <assert.h>
#include <stdio.h>

int main(void){
    char dir[]="/tmp/macmony-cache-XXXXXX";
    assert(mkdtemp(dir) && chdir(dir)==0);
    uid_t uid=getuid();
    gid_t gid=getgid();
    assert(mkdir("data",0700)==0 && mkdir("data/local",0700)==0);
    const char *cache="data/local/" HR_CACHE_NAME;
    assert(setenv("MESA_SHADER_CACHE_DISABLE","true",1)==0);
    assert(!hr_desktop_cache(".","boot hr.shadercache=0",uid,gid));
    assert(access(cache,F_OK)!=0);
    assert(mkdir("other",0700)==0 && symlink("../../other",cache)==0);
    assert(!hr_desktop_cache(".","boot",uid,gid));
    assert(unlink(cache)==0);
    int fd=open(cache,O_WRONLY|O_CREAT|O_EXCL,0600);
    assert(fd>=0 && close(fd)==0);
    assert(!hr_cache_ready(".",uid,gid) && unlink(cache)==0);
    assert(mkdir(cache,0700)==0 && chmod(cache,0755)==0);
    assert(!hr_desktop_cache(".","boot",uid,gid));
    assert(getenv("MESA_SHADER_CACHE_DISABLE"));
    assert(rmdir(cache)==0 && hr_desktop_cache(".","boot",uid,gid));
    assert(!getenv("MESA_SHADER_CACHE_DISABLE"));
    assert(strcmp(getenv("MESA_SHADER_CACHE_DIR"),HR_CACHE_DIR)==0);
    assert(strcmp(getenv("MESA_SHADER_CACHE_MAX_SIZE"),"256M")==0);
    assert(!hr_cache_ready(".",uid+1,gid));
    assert(!hr_cache_ready(".",uid,gid+1));
    assert(hr_cache_ready(".",uid,gid));
    assert(rmdir(cache)==0 && rmdir("data/local")==0);
    assert(symlink("../other","data/local")==0);
    assert(!hr_cache_ready(".",uid,gid));
    assert(unlink("data/local")==0 && rmdir("data")==0 && rmdir("other")==0);
    assert(chdir("/")==0 && rmdir(dir)==0);
    puts("PASS shader cache ownership, permissions, reuse, opt-out and symlink rejection");
}
