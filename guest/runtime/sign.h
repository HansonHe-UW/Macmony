// HarmonyOS installs only packages of the publishers on its lists (system/etc/security). A fresh
// instance knows three: Huawei's store, Huawei's system apps and OpenHarmony. Upstream adds a key of
// its own before every start and signs packages with it (Droidmony Signer.kt, Installer.before,
// Installer.hap). The same is done here with upstream's Kotlin, run by this Linux guest's own Java
// runtime (installer/Sign.kt). The key is made on this disk at its first use and lies outside
// HarmonyOS' root: HarmonyOS' programs cannot read it, and it never reaches the Mac.
#define SIGN_KEYS "/data/pc/sign"
#define SIGN_JAVA "/usr/lib/jvm/java-21-openjdk/bin/java"
#define SIGN_LISTS ROOT "/system/etc/security"
static int run_signer(const char *verb,const char *one,const char *two){
    pid_t p=fork();
    if(!p){
        alarm(300);
        log_redirect("/tmp/sign.log");
        clearenv();
        setenv("HOME","/tmp",1);setenv("LANG","C.UTF-8",1);setenv("PATH","/usr/lib/jvm/java-21-openjdk/bin",1);
        umask(022);
        execl(SIGN_JAVA,"java","-Xmx512m","-XX:+UseSerialGC","-XX:-UsePerfData","-XX:TieredStopAtLevel=1",
              "-Djava.awt.headless=true","-Dfile.encoding=UTF-8","-cp","/opt/hr/installer.jar:/opt/hr/kotlin-stdlib.jar",
              "hr.SignKt",verb,SIGN_KEYS,one,two,(char*)NULL);
        _exit(127);
    }
    return wait_child(p);
}
static int file_has(const char *path,const char *needle){
    FILE *f=fopen(path,"r");if(!f)return 0;
    static char text[256<<10];
    size_t n=fread(text,1,sizeof text-1,f);fclose(f);text[n]=0;
    return strstr(text,needle)!=NULL;
}
static int sideload_known(void){
    return !access(SIGN_KEYS "/app.key",R_OK) && file_has(SIGN_LISTS "/trusted_apps_sources.json","droidmony sideload");
}
// Before init: HarmonyOS reads the lists when it starts.
static void sideload_trust(void){
    if(sideload_known()){puts("SIGN trusted=1 kept");return;}
    if(access(SIGN_JAVA,X_OK)){puts("SIGN unavailable: this image has no Java runtime");return;}
    int rc=run_signer("trust",SIGN_LISTS,NULL);
    chmod(SIGN_KEYS,0700);
    printf("SIGN trust rc=%d trusted=%d\n",rc,sideload_known());
    if(rc||!sideload_known())tail_log("/tmp/sign.log",8,0);
}
// A package the system refused, written anew with this instance's signature. 0 if `path` now holds it.
static int sideload_sign(const char *path){
    if(!sideload_known()){puts("SIGN skipped: the key is not on this instance's lists");return -1;}
    char out[200];
    if(snprintf(out,sizeof out,"%s.signed",path)>=(int)sizeof out)return -1;
    int rc=run_signer("sign",path,out);
    tail_log("/tmp/sign.log",4,0);
    if(rc||chmod(out,0644)||rename(out,path)){unlink(out);printf("SIGN failed rc=%d\n",rc);return -1;}
    return 0;
}
