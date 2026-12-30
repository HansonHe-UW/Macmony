// LinuxKit runs the data plane. Publish the same lease to Droidmony's
// network control plane before starting msh -d, with IN_MOVED_TO on changes.
#include <arpa/inet.h>
#include <net/if.h>
#include <sys/ioctl.h>
#include <stdint.h>
#include <linux/sockios.h>

struct desktop_network {
    struct in_addr ip, mask, gateway, dns;
    unsigned prefix;
    int connected;
    char device[IFNAMSIZ];
};
static struct desktop_network lease;

static uint32_t msh_number(struct in_addr addr){
    const unsigned char *b=(const unsigned char*)&addr.s_addr;
    return (uint32_t)b[0]|(uint32_t)b[1]<<8|(uint32_t)b[2]<<16|(uint32_t)b[3]<<24;
}
static int prefix_length(struct in_addr mask) {
    uint32_t n=ntohl(mask.s_addr);
    int bits=0;
    while(n&0x80000000u){n<<=1;bits++;}
    return n?-1:bits;
}
static int read_ipv4(int fd,const char *name,unsigned long op,struct in_addr *addr){
    struct ifreq req={0};
    snprintf(req.ifr_name,sizeof req.ifr_name,"%s",name);
    if(ioctl(fd,op,&req)<0 || req.ifr_addr.sa_family!=AF_INET)return -1;
    *addr=((struct sockaddr_in*)&req.ifr_addr)->sin_addr;
    return 0;
}
static int route4(FILE *table,char dev[IFNAMSIZ],struct in_addr *gw) {
    char row[512],name[IFNAMSIZ];
    unsigned dst,gateway,flags,metric,mask,best=~0u;
    while(fgets(row,sizeof row,table)){
        if(sscanf(row,"%15s %x %x %x %*u %*u %u %x",name,&dst,&gateway,&flags,&metric,&mask)!=6)continue;
        if(dst||mask||!gateway||(flags&3)!=3||metric>=best)continue;
        snprintf(dev,IFNAMSIZ,"%s",name);
        gw->s_addr=gateway; // /proc/net/route uses the local integer representation.
        best=metric;
    }
    return best!=~0u;
}
static int nameserver4(FILE *f,struct in_addr *addr) {
    char line[256],ip[64];
    while(fgets(line,sizeof line,f)){
        struct in_addr a;
        if(sscanf(line," nameserver %63s",ip)==1 && inet_pton(AF_INET,ip,&a)==1 && a.s_addr){
            *addr=a;return 1;
        }
    }
    return 0;
}
static int discover_network(struct desktop_network *net) {
    *net=(struct desktop_network){.prefix=24,.device="eth0"};
    inet_pton(AF_INET,"192.0.0.2",&net->ip);
    inet_pton(AF_INET,"192.0.0.1",&net->gateway);
    inet_pton(AF_INET,"8.8.8.8",&net->dns);
    inet_pton(AF_INET,"255.255.255.0",&net->mask);
    FILE *fp=fopen("/proc/net/route","r");
    int routed=fp && route4(fp,net->device,&net->gateway);
    if(fp)fclose(fp);
    fp=fopen("/proc/net/pnp","r");
    int dns=fp && nameserver4(fp,&net->dns);
    if(fp)fclose(fp);
    int fd=socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC,0);
    if(fd<0)return -1;
    struct in_addr a;
    int assigned=!read_ipv4(fd,net->device,SIOCGIFADDR,&a) && a.s_addr;
    if(assigned)net->ip=a;
    int mask=!read_ipv4(fd,net->device,SIOCGIFNETMASK,&a) && prefix_length(a)>0;
    if(mask){net->mask=a;net->prefix=(unsigned)prefix_length(a);}
    close(fd);
    net->connected=assigned && routed;
    printf("NETWORK source device=%s address=%d mask=%d route=%d pnp_dns=%d\n",
           net->device,assigned,mask,routed,dns);
    return 0;
}
static int net_file(const char *path,const char *text) {
    char tmp[512];int l=snprintf(tmp,sizeof tmp,"%s.new",path);
    if(l<0||(size_t)l>=sizeof tmp)return -1;
    int fd=open(tmp,O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC|O_NOFOLLOW,0644);
    if(fd<0)return -1;
    size_t left=strlen(text);
    while(left){
        ssize_t r=write(fd,text,left);
        if(r<0 && errno==EINTR)continue;
        if(r<=0)break;
        text+=r;left-=(size_t)r;
    }
    if(close(fd)||left||rename(tmp,path)){unlink(tmp);return -1;}
    return 0;
}
static int publish_network(const struct desktop_network *net,unsigned kind){
    char line[128];
    snprintf(line,sizeof line,"%u %u %u %u %u\n",msh_number(net->ip),net->prefix,
             msh_number(net->gateway),msh_number(net->dns),kind);
    const char *copies[]={ROOT "/dev/msh/net","/data/pc/run/net"};
    for(int j=0;j<2;j++){
        if(net_file(copies[j],line))return -1;
        char verify[128]={0};int fd=open(copies[j],O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
        if(fd<0)return -1;
        ssize_t n=read(fd,verify,sizeof verify-1);close(fd);
        if(n!=(ssize_t)strlen(line)||strcmp(verify,line))return -1;
    }
    printf("NETWORK run/net verified=2 %s",line);
    return 0;
}
static int network_sysfs(void){
    const char *devices[]={"lo","eth0","wlan0","rmnet0"};
    const char *counters[]={"rx_bytes","tx_bytes","rx_packets","tx_packets","rx_errors","tx_errors","rx_dropped","tx_dropped"};
    for(int i=0;i<4;i++){
        char path[384],mac[24],idx[8];
        snprintf(path,sizeof path,"sys/class/net/%s/statistics",devices[i]);mkpath(path);
        snprintf(idx,sizeof idx,"%d",i+1);
        snprintf(mac,sizeof mac,"02:6d:73:68:00:%02x",i);
        const char *fields[][2]={
            {"address",i?mac:"00:00:00:00:00:00"},{"mtu",i?"1500":"65536"},
            {"carrier","1"},{"operstate",i?"up":"unknown"},{"type",i?"1":"772"},
            {"speed","1000"},{"duplex","full"},{"ifindex",idx},{"flags",i?"0x1003":"0x9"}};
        for(size_t j=0;j<sizeof fields/sizeof *fields;j++){
            char text[36];
            snprintf(path,sizeof path,ROOT "/sys/class/net/%s/%s",devices[i],fields[j][0]);
            snprintf(text,sizeof text,"%s\n",fields[j][1]);
            if(net_file(path,text))return -1;
        }
        for(int j=0;j<8;j++){
            snprintf(path,sizeof path,ROOT "/sys/class/net/%s/statistics/%s",devices[i],counters[j]);
            if(net_file(path,"0\n"))return -1;
        }
    }
    return 0;
}
static int prepare_network(void){
    mkpath("dev/msh");
    if(discover_network(&lease)<0||network_sysfs()<0)return -1;
    char ip[16],mask[16],gw[16],dns[16];
    inet_ntop(AF_INET,&lease.ip,ip,sizeof ip);
    inet_ntop(AF_INET,&lease.mask,mask,sizeof mask);
    inet_ntop(AF_INET,&lease.gateway,gw,sizeof gw);
    inet_ntop(AF_INET,&lease.dns,dns,sizeof dns);
    printf("NETWORK %s ip=%s/%u mask=%s gateway=%s dns=%s\n",lease.device,ip,lease.prefix,mask,gw,dns);
    const char *cfg=ROOT "/system/etc/communication/netmanager_ext";
    struct stat st;
    int found=!stat(cfg,&st)&&S_ISDIR(st.st_mode);
    if(found){
        char json[512],path[256];
        snprintf(path,sizeof path,"%s/ethernet_interfaces.json",cfg);
        snprintf(json,sizeof json,"{\"config_ethernet_interfaces\":[{\"iface\":\"eth0\",\"caps\":[11,12,15],"
            "\"ip\":\"%s\",\"gateway\":\"%s\",\"dns\":\"%s\",\"netmask\":\"%s\","
            "\"route\":\"0.0.0.0\",\"routemask\":\"0.0.0.0\"}]}\n",ip,gw,dns,mask);
        if(net_file(path,json))return -1;
    }
    printf("NETWORK sysfs=4 ethernet_config=%d\n",found);
    return publish_network(&lease,lease.connected?1:0);
}
