#include <stdio.h>
extern "C" int HiLogPrint(int,int level,unsigned,const char*tag,const char*fmt,...){
    if(level>=6) fprintf(stderr,"%s: %s\n",tag,fmt);
    return 0;
}
