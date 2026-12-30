// Lab transport. Acknowledgements signal eventfd only in this guest.
// eventfd is not a sync_file and must not be imported into Vulkan.
#include <sys/eventfd.h>
static bool fences() { return true; }
static struct HrPending { u64 seq; int fd; } pending[64];
static int seq_fd(u64 seq) {
    Xl.lock();
    HrPending &p=pending[seq%64];
    if (seq<=X.done || p.seq) { Xl.unlock(); return -1; }
    int fd=eventfd(0,EFD_CLOEXEC);
    int keep=fd>=0?fcntl(fd,F_DUPFD_CLOEXEC,0):-1;
    if(keep>=0) p={seq,keep};
    else if(fd>=0) { close(fd); fd=-1; }
    Xl.unlock();
    return fd;
}
static void seq_done(u64 seq) {
    Xl.lock();
    if(seq>X.done) X.done=seq;
    for(auto &p:pending) if(p.seq && p.seq<=seq) {
        eventfd_write(p.fd,1); close(p.fd); p={};
    }
    Xl.unlock();
}
