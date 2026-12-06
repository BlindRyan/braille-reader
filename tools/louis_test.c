#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "liblouis.h"
int main(int argc,char**argv){
  const char* table=argv[1]; int mode=atoi(argv[2]); /* 0 back, 1 forward */
  char buf[4096]; fgets(buf,sizeof buf,stdin); buf[strcspn(buf,"\n")]=0;
  /* utf8 -> widechar */
  widechar in[4096]; int n=0; unsigned char*p=(unsigned char*)buf;
  while(*p){unsigned c=*p++; if(c>=0xE0){c=((c&15)<<12)|((p[0]&63)<<6)|(p[1]&63);p+=2;} else if(c>=0xC0){c=((c&31)<<6)|(p[0]&63);p++;} in[n++]=c;}
  widechar out[8192]; int ilen=n, olen=8192;
  int ok = mode? lou_translateString(table,in,&ilen,out,&olen,NULL,NULL,dotsIO|ucBrl) : lou_backTranslateString(table,in,&ilen,out,&olen,NULL,NULL,0);
  if(!ok){printf("FAIL\n");return 1;}
  for(int i=0;i<olen;i++){unsigned c=out[i]; if(c<0x80)putchar(c); else if(c<0x800){putchar(0xC0|c>>6);putchar(0x80|(c&63));} else {putchar(0xE0|c>>12);putchar(0x80|((c>>6)&63));putchar(0x80|(c&63));}}
  putchar('\n'); return 0;}
