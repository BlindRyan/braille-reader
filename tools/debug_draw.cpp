#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
#include "../app/src/main/cpp/braille_engine.h"
#include <cstdio>
#include <vector>
#include <cstdlib>
#include <string>
using namespace be;
int main(int argc,char**argv){
  int w,h,c; unsigned char* g=stbi_load(argv[1],&w,&h,&c,1);
  std::vector<GridResult> res;
  if(getenv("GTDOTS")){ std::string img=argv[1]; std::string csv=img.substr(0,img.size()-4)+".csv"; FILE*f=fopen(csv.c_str(),"r"); std::vector<std::pair<float,float>> pts; float l,t,r,b; int lab;
    while(fscanf(f,"%f;%f;%f;%f;%d",&l,&t,&r,&b,&lab)==5){ l*=w;r*=w;t*=h;b*=h; for(int k=0;k<6;k++) if(lab&(1<<k)) pts.push_back({l+(r-l)*(k<3?0.25f:0.75f), t+(b-t)*((k%3)*2+1)/6.f}); }
    fclose(f); g_debug=DebugInfo(); g_debug.scale=1; g_debug.D=20; for(auto&p:pts) g_debug.dots.push_back({p.first,p.second,1,0}); res=decodePoints(pts);} else res=decode(g,w,h,w);
  printf("scale=%.3f sigma=%.2f D=%.1f light=(%.2f,%.2f) dots=%zu\n",g_debug.scale,g_debug.sigma,g_debug.D,g_debug.lx,g_debug.ly,g_debug.dots.size());
  for(auto&r:res){printf("group %d dots %d assigned %d lines %zu\n",r.group,r.dotCount,r.assigned,r.lines.size()); printf("%s\n",toUnicodeBraille(r.lines).c_str());}
  std::vector<unsigned char> rgb((size_t)w*h*3);
  for(int i=0;i<w*h;i++) rgb[i*3]=rgb[i*3+1]=rgb[i*3+2]=g[i];
  int rad=std::max(1,(int)(g_debug.D/g_debug.scale*0.12f));
  for(auto&d:g_debug.dots){int cx=(int)d.x,cy=(int)d.y; for(int y=-rad;y<=rad;y++)for(int x=-rad;x<=rad;x++){int X=cx+x,Y=cy+y; if(X<0||Y<0||X>=w||Y>=h)continue; unsigned char*p=&rgb[((size_t)Y*w+X)*3]; if(d.group==0){p[0]=255;p[1]=0;p[2]=0;}else{p[0]=0;p[1]=80;p[2]=255;}}}
  int grp = argc>3? atoi(argv[3]) : res.empty()?0:res[0].group;
  for(auto&d:g_debug.slots){ if(d.group!=grp) continue; int cx=(int)(d.x/g_debug.scale),cy=(int)(d.y/g_debug.scale); int r2=rad+2; for(int y=-r2;y<=r2;y++)for(int x=-r2;x<=r2;x++){ if(abs(x)!=r2&&abs(y)!=r2) continue; int X=cx+x,Y=cy+y; if(X<0||Y<0||X>=w||Y>=h)continue; unsigned char*p=&rgb[((size_t)Y*w+X)*3]; if(d.v>0){p[0]=0;p[1]=230;p[2]=0;}else{p[0]=255;p[1]=220;p[2]=0;}}}
  stbi_write_jpg(argv[2],w,h,3,rgb.data(),90);
}
