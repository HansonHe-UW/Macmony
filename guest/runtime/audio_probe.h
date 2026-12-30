// Only present in HR_AUDIO_TEST builds. Exercise the firmware's renderer, not the
// Linux PCM bridge directly. Two quiet pulses separated by a renderer pause.
#include <stdint.h>
static unsigned tone_frames;
static int tone_write(void *renderer,void *ctx,void *dst,int32_t len){
    (void)renderer;(void)ctx;
    if(!dst||len<0||len%4)return 1;
    int16_t *out=dst;
    unsigned n=(unsigned)len/4;
    unsigned start=__atomic_fetch_add(&tone_frames,n,__ATOMIC_RELAXED);
    for(unsigned i=0;i<n;i++){
        unsigned f=start+i;
        int phase=(int)(f%100);
        int ramp=f<480?(int)f:f<13920?480:f<14400?14400-(int)f:0;
        int sample=((phase<50?phase:100-phase)-25)*16*ramp/480;
        out[2*i]=out[2*i+1]=(int16_t)sample;
    }
    return 0;
}
static int ohos_audio(void){
    void *lib=dlopen("/system/lib64/ndk/libohaudio.so",RTLD_NOW|RTLD_LOCAL);
    if(!lib)lib=dlopen("libohaudio.so",RTLD_NOW|RTLD_LOCAL);
    if(!lib){printf("OHOS AUDIO missing %.150s\n",dlerror());return 1;}
#define LOAD(symbol,...) int (*symbol)(__VA_ARGS__)=dlsym(lib,#symbol); \
    if(!symbol){puts("OHOS AUDIO missing " #symbol);return 2;}
    LOAD(OH_AudioStreamBuilder_Create,void**,int)
    LOAD(OH_AudioStreamBuilder_SetSamplingRate,void*,int)
    LOAD(OH_AudioStreamBuilder_SetChannelCount,void*,int)
    LOAD(OH_AudioStreamBuilder_SetSampleFormat,void*,int)
    LOAD(OH_AudioStreamBuilder_SetRendererWriteDataCallback,void*,int (*)(void*,void*,void*,int32_t),void*)
    LOAD(OH_AudioStreamBuilder_GenerateRenderer,void*,void**)
    LOAD(OH_AudioStreamBuilder_Destroy,void*)
    LOAD(OH_AudioRenderer_Start,void*)
    LOAD(OH_AudioRenderer_Pause,void*)
    LOAD(OH_AudioRenderer_Stop,void*)
    LOAD(OH_AudioRenderer_Release,void*)
#undef LOAD
    void *builder=NULL,*renderer=NULL;
    int result=0;
#define CHECK(call) do{int rc=(call);if(rc){printf("OHOS AUDIO " #call " error=%d\n",rc);result=3;goto done;}}while(0)
    CHECK(OH_AudioStreamBuilder_Create(&builder,1)); // AUDIOSTREAM_TYPE_RENDERER
    CHECK(OH_AudioStreamBuilder_SetSamplingRate(builder,48000));
    CHECK(OH_AudioStreamBuilder_SetChannelCount(builder,2));
    CHECK(OH_AudioStreamBuilder_SetSampleFormat(builder,1)); // S16LE
    CHECK(OH_AudioStreamBuilder_SetRendererWriteDataCallback(builder,tone_write,NULL));
    CHECK(OH_AudioStreamBuilder_GenerateRenderer(builder,&renderer));
    for(int pass=0;pass<2;pass++){
        __atomic_store_n(&tone_frames,0,__ATOMIC_RELAXED);
        CHECK(OH_AudioRenderer_Start(renderer));
        usleep(600000);
        if(pass==0){CHECK(OH_AudioRenderer_Pause(renderer));}
        else {CHECK(OH_AudioRenderer_Stop(renderer));}
        unsigned frames=__atomic_load_n(&tone_frames,__ATOMIC_RELAXED);
        printf("OHOS AUDIO %s frames=%u\n",pass==0?"pause":"stop",frames);
        if(frames<14400){result=4;break;}
        if(!pass)usleep(300000);
    }
done:
    if(renderer)OH_AudioRenderer_Release(renderer);
    if(builder)OH_AudioStreamBuilder_Destroy(builder);
    return result;
#undef CHECK
}
