// Narrow diagnostics on the offline test image. Only report bundle lifecycle data.
static void inspect_package_error(const char *line) {
    static int noted=0, samples=0, examples=0;
    static char history[15][220];
    static int recorded=0;
    if(!strstr(line,"/foundation/BMS")&&!strstr(line,"/installs/BMS"))return;
    if(strcasestr(line,"token")||strcasestr(line,"account_info")||strcasestr(line,"password")||
       strstr(line,".key")||strstr(line,"OpenUuidFile"))return;
    char buf[224];
    const char *p=strstr(line,"/BMS");
    if(!p)return;
    snprintf(buf,sizeof buf,"%.218s",p);
    buf[strcspn(buf,"\r\n")]=0;
    if(strstr(p,"BMSHelper")||strstr(p,"BMSCommon: del ")||strstr(p,"BMSQuery")||
       strstr(p,"GoToFirstRow")||strstr(p,"preInstall bundleInfo")||strstr(p,"QueryData fail")||
       strstr(p,"GetForegroundOsAccountLocalId")||strstr(p,"GetInnerPatchInfo")||strstr(p,"DeleteDirFast")||
       strstr(p,"GetBundleInfo")||strstr(p,"bundle not exist")) return;
    int focus=strcasestr(buf,"sceneboard")||strcasestr(buf,"hishell")||strcasestr(buf,"hwstartupguide")||strcasestr(buf,"settingsdata");
    if(!recorded && strstr(p,"DeleteBundleInfo") && focus){
        for(int i=samples>15?samples-15:0;i<samples;i++)printf("PRIOR %s\n",history[i%15]);
        recorded=1;
    }
    if(focus && examples++<22)printf("APPTRACE %s\n",buf);
    if(strstr(line," E ") && noted<35 && !strstr(p,"BMSCommon:") && !strstr(p,"BMSQuery:") &&
       (strstr(p,"BMSInstaller")||strstr(p,"fail")||strstr(p,"error"))){
        static char previous[35][128];const char *a=strstr(buf,"]");if(!a)a=buf;
        for(int j=0;j<noted;j++)if(!strncmp(a,previous[j],18))return;
        snprintf(previous[noted++],128,"%.126s",a);printf("PREINSTALL %s\n",buf);
    }
    snprintf(history[samples++%15],220,"%s",buf);
}
