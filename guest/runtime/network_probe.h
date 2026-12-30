// Diagnostic program loaded by HarmonyOS' own dynamic loader under msh.
// No Linux-side curl, user credentials or response body in the serial log.
#include <curl/curl.h>
#include <sys/ioctl.h>
#include <arpa/inet.h>
#include <net/if.h>
#include <netdb.h>
#include <sys/socket.h>
#include <stdint.h>
static size_t receive_test_data(char *buf,size_t size,size_t nmemb,void *ctx){
    (void)buf;
    *(size_t*)ctx+=size*nmemb;
    return size*nmemb;
}
static int ohos_web(void) {
    const char *path="/system/lib64/platformsdk/libcurl_shared.z.so";
    void *lib=dlopen(path,RTLD_NOW|RTLD_LOCAL);
    if(!lib){printf("OHOS curl missing %.180s\n",dlerror());return 1;}
#define API_CALL(fn) __typeof__(&fn) p_##fn=(__typeof__(&fn))dlsym(lib,#fn); if(!p_##fn){puts("OHOS missing " #fn);return 2;}
    API_CALL(curl_easy_init)
    API_CALL(curl_easy_setopt)
    API_CALL(curl_easy_getinfo)
    API_CALL(curl_easy_perform)
    API_CALL(curl_easy_cleanup)
    API_CALL(curl_easy_strerror)
#undef API_CALL
    CURL *client=p_curl_easy_init();if(!client)return 3;
    size_t bytes=0;
    char error[CURL_ERROR_SIZE]={0};
#define OPTION(k,v) if(p_curl_easy_setopt(client,k,v)!=CURLE_OK){p_curl_easy_cleanup(client);return 4;}
    OPTION(CURLOPT_URL,"https://example.com/")
    OPTION(CURLOPT_NOSIGNAL,1L)
    OPTION(CURLOPT_CONNECTTIMEOUT,5L)
    OPTION(CURLOPT_TIMEOUT,9L)
    OPTION(CURLOPT_SSL_VERIFYPEER,1L)
    OPTION(CURLOPT_SSL_VERIFYHOST,2L)
    OPTION(CURLOPT_ERRORBUFFER,error)
    OPTION(CURLOPT_WRITEFUNCTION,receive_test_data)
    OPTION(CURLOPT_WRITEDATA,&bytes)
#undef OPTION
    CURLcode rc=p_curl_easy_perform(client);
    long http=0,verify=-1;
    p_curl_easy_getinfo(client,CURLINFO_RESPONSE_CODE,&http);
    p_curl_easy_getinfo(client,CURLINFO_SSL_VERIFYRESULT,&verify);
    printf("OHOS HTTPS library=%s url=https://example.com/ rc=%d status=%ld verify=%ld bytes=%zu\n",
           path,(int)rc,http,verify,bytes);
    if(rc)printf("OHOS HTTP error %.90s %.140s\n",p_curl_easy_strerror(rc),error);
    p_curl_easy_cleanup(client);
    return rc || verify || http!=200 || !bytes ? 5:0;
}
static int ohos_network(int request){
    int fd=socket(AF_INET,SOCK_DGRAM,0);
    struct ifreq req={0};strcpy(req.ifr_name,"eth0");
    int flags=fd>=0 && !ioctl(fd,SIOCGIFFLAGS,&req) ? req.ifr_flags:0;
    char ip[16]="none";
    if(fd>=0 && !ioctl(fd,SIOCGIFADDR,&req))
        inet_ntop(AF_INET,&((struct sockaddr_in*)&req.ifr_addr)->sin_addr,ip,sizeof ip);
    if(fd>=0)close(fd);
    printf("OHOS eth0 flags=%#x running=%d ip=%s\n",flags,!!(flags&IFF_RUNNING),ip);
    void *h=dlopen("/system/lib64/ndk/libnet_connection.so",RTLD_NOW|RTLD_LOCAL);
    if(h){
        int32_t (*has)(int32_t*)=(int32_t(*)(int32_t*))dlsym(h,"OH_NetConn_HasDefaultNet");
        int32_t (*get)(void*)=(int32_t(*)(void*))dlsym(h,"OH_NetConn_GetDefaultNet");
        int32_t active=-1,handle[32]={-1};
        int hr=has?has(&active):-1,gr=get?get(handle):-1;
        printf("OHOS default has_rc=%d active=%d net_rc=%d id=%d\n",hr,active,gr,handle[0]);
    }else printf("OHOS NetConn missing %.155s\n",dlerror());
    return request?ohos_web():0;
}
