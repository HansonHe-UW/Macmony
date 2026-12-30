// Guest-only H.264 and HEVC decoder for Droidmony's OMX adapter.
// No media is opened on macOS; input/output are private shared buffers.
#include "link.h"
#include <pthread.h>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/error.h>
}
static int workers;
static constexpr size_t MAX_PACKET=16u<<20;
static constexpr int MAX_SESSIONS=8;
static bool map_size(int fd,size_t length){
    struct stat st{};
    return fd>=0 && !fstat(fd,&st) && S_ISREG(st.st_mode) && st.st_size>=0 &&
        length>0 && (u64)st.st_size>=length;
}

static bool copy_frame(const AVFrame *pic,const VMsg&m,int fd) {
    int w=pic->width,h=pic->height;
    if (!map_size(fd,m.size) || m.size>(128u<<20) || w<1 || h<1 || w>4096 || h>4096 ||
         m.stride<1 || m.stride>65536 || m.w<w || m.h<h)return false;
    bool ten=pic->format==AV_PIX_FMT_YUV420P10LE;
    if(!ten && pic->format!=AV_PIX_FMT_YUV420P && pic->format!=AV_PIX_FMT_YUVJ420P)return false;
    bool p010=m.color==35 || m.color==36;
    if(!p010 && m.color!=24 && m.color!=25)return false;
    bool swap=m.color==25 || m.color==36;
    size_t cw=(w+1)/2,ch=(h+1)/2;
    size_t row=m.stride;
    if(row<2*cw*(p010?2:1) || m.uv<row*h || m.uv>m.size || row*ch>m.size-m.uv)return false;
    auto dst=(u8*)mmap(nullptr,m.size,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    if(dst==MAP_FAILED)return false;
    for(int y=0;y<h;y++){
        const u8 *s=pic->data[0]+y*pic->linesize[0];
        u8 *line=dst+y*row;
        if(!ten&&!p010)memcpy(line,s,w);
        else for(int x=0;x<w;x++){
            unsigned v=ten?((const uint16_t*)s)[x]:s[x]<<2;
            if(p010)((uint16_t*)line)[x]=v<<6; else line[x]=v>>2;
        }
    }
    for(size_t y=0;y<ch;y++){
        u8 *line=dst+m.uv+y*row;
        for(int i=0;i<2;i++){
            int plane=swap?2-i:i+1;
            const u8 *s=pic->data[plane]+(int)y*pic->linesize[plane];
            for(size_t x=0;x<cw;x++){
                unsigned v=ten?((const uint16_t*)s)[x]:s[x]<<2;
                if(p010)((uint16_t*)line)[2*x+i]=v<<6;else line[2*x+i]=v>>2;
            }
        }
    }
    munmap(dst,m.size);
    return true;
}

struct Decoder {
    int socket;
    AVCodecContext *codec;
    AVPacket *packet;
    AVFrame *pic;
    u8 *data;
    size_t cap;
    bool ready,ended,draining;
    int in,out,width,height;
    bool shm(int fd,size_t n) {
        if(n>MAX_PACKET || !map_size(fd,n))return false;
        auto ptr=(u8*)mmap(nullptr,n,PROT_READ,MAP_SHARED,fd,0);
        if(ptr==MAP_FAILED)return false;
        if(data)munmap(data,cap);
        data=ptr;cap=n;
        return true;
    }
    int pull(){
        if(ready||ended)return 0;
        int r=avcodec_receive_frame(codec,pic);
        if(r==AVERROR(EAGAIN))return 0;
        if(r==AVERROR_EOF){ended=true;return 0;}
        if(r<0)return r;
        width=pic->width;height=pic->height;ready=true;
        return 0;
    }
    int next(VMsg&m,int fd){
        m.status=VS_NONE;
        if(m.op==V_FLUSH){
            avcodec_flush_buffers(codec);av_frame_unref(pic);
            ready=ended=draining=false;
        }else if(m.op==V_SHM){
            if(!shm(fd,m.size))return -1;
        }else if(m.op==V_IN){
            if(!m.size || m.size>cap || m.size>MAX_PACKET)return -1;
            int r=av_new_packet(packet,(int)m.size);
            if(r<0)return r;
            memcpy(packet->data,data,m.size);
            packet->pts=m.pts;
            r=avcodec_send_packet(codec,packet);
            av_packet_unref(packet);
            if(r==AVERROR(EAGAIN))m.status=VS_BUSY;
            else if(r<0 && !(m.flags&0x80))return r;
            else ++in;
            if((r=pull())<0)return r;
        }else if(m.op==V_OUT){
            int r=pull();if(r<0)return r;
            if(m.eos && !draining && !ready) {
                r=avcodec_send_packet(codec,nullptr);
                if(!r||r==AVERROR_EOF)draining=true;
                else if(r!=AVERROR(EAGAIN))return r;
                if((r=pull())<0)return r;
            }
            if(ready && m.w>=width && m.h>=height){
                if(!copy_frame(pic,m,fd)){
                    printf("VIDEO layout error %dx%d src=%d dst=%d stride=%d\n",width,height,pic->format,m.color,m.stride);
                    return -1;
                }
                if(!out)printf("VIDEO decoded %dx%d format=%u\n",width,height,m.color);
                m.pts=pic->pts==AV_NOPTS_VALUE?0:pic->pts;
                m.status=VS_PIC;out++;av_frame_unref(pic);ready=false;
                if((r=pull())<0)return r;
            }else if(ended)m.status=VS_END;
        }else if(m.op!=V_CLOSE)return -1;
        m.ready=ready?1:0;m.inflight=0;m.w=width;m.h=height;
        return 0;
    }
    void destroy(){
        if(data)munmap(data,cap);
        avcodec_free_context(&codec);av_packet_free(&packet);av_frame_free(&pic);
        free(this);
    }
};

static void *serve_video(void *arg){
    auto *v=(Decoder*)arg;
    for(;;){
        VMsg m{};
        iovec vec={&m,sizeof m};alignas(8) char control[CMSG_SPACE(4)]{};
        msghdr header{};header.msg_iov=&vec;header.msg_iovlen=1;header.msg_control=control;header.msg_controllen=sizeof control;
        ssize_t n=recvmsg(v->socket,&header,MSG_CMSG_CLOEXEC);
        if(n<0 && errno==EINTR)continue;
        if(n<=0)break;
        int fd=-1;
        for(auto c=CMSG_FIRSTHDR(&header);c;c=CMSG_NXTHDR(&header,c)){
            if(c->cmsg_level!=SOL_SOCKET||c->cmsg_type!=SCM_RIGHTS)continue;
            int *handles=(int*)CMSG_DATA(c);
            for(size_t i=0;i<(c->cmsg_len-CMSG_LEN(0))/sizeof(int);i++){
                if(fd<0)fd=handles[i];else close(handles[i]);
            }
        }
        int result=n==sizeof m && !(header.msg_flags&(MSG_TRUNC|MSG_CTRUNC))?v->next(m,fd):-1;
        if(fd>=0)close(fd);
        m.err=result;if(result<0)m.status=-1;
        if(send(v->socket,&m,sizeof m,MSG_NOSIGNAL)!=(ssize_t)sizeof m||m.op==V_CLOSE||result<0)break;
    }
    printf("VIDEO end %d packets %d delivered\n",v->in,v->out);
    close(v->socket);v->destroy();__atomic_sub_fetch(&workers,1,__ATOMIC_RELAXED);
    return nullptr;
}
bool start_video(int s,DMsg& msg,int fd){
    if(fd<0 || msg.fmt>1 || __atomic_load_n(&workers,__ATOMIC_RELAXED)>=MAX_SESSIONS)return false;
    auto *v=(Decoder*)calloc(1,sizeof(Decoder));if(!v)return false;
    auto *c=avcodec_find_decoder(msg.fmt?AV_CODEC_ID_HEVC:AV_CODEC_ID_H264);
    v->codec=c?avcodec_alloc_context3(c):nullptr;
    v->packet=av_packet_alloc();v->pic=av_frame_alloc();v->socket=s;
    if(!v->codec||!v->packet||!v->pic||!v->shm(fd,msg.size)){v->destroy();return false;}
    v->codec->max_pixels=4096*4096;v->codec->thread_count=1;
    av_log_set_level(AV_LOG_ERROR);
    if(avcodec_open2(v->codec,c,nullptr)<0){v->destroy();return false;}
    msg.n=0;
    if(!d_send(s,msg,D_HEAD,nullptr,0)){v->destroy();return false;}
    pthread_t worker;pthread_attr_t attr;pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr,2<<20);
    __atomic_add_fetch(&workers,1,__ATOMIC_RELAXED);
    int rc=pthread_create(&worker,&attr,serve_video,v);
    pthread_attr_destroy(&attr);
    if(rc){__atomic_sub_fetch(&workers,1,__ATOMIC_RELAXED);v->destroy();close(s);return true;}
    pthread_detach(worker);printf("VIDEO decoder=%s\n",c->name);return true;
}
