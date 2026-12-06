#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#include "../app/src/main/cpp/reader.h"
#include <chrono>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <cctype>
#include <algorithm>
using namespace be;
static std::vector<std::string> words(const std::string& s){ std::vector<std::string> v; std::string w; for(char c: s){ if(isalnum((unsigned char)c)) w+=tolower(c); else { if(!w.empty()) v.push_back(w); w.clear(); } } if(!w.empty()) v.push_back(w); return v; }
static int ed(const std::vector<std::string>& a,const std::vector<std::string>& b){ std::vector<int> p(b.size()+1),c(b.size()+1); for(size_t j=0;j<=b.size();j++)p[j]=j; for(size_t i=1;i<=a.size();i++){c[0]=i; for(size_t j=1;j<=b.size();j++) c[j]=std::min(std::min(p[j]+1,c[j-1]+1),p[j-1]+(int)(a[i-1]!=b[j-1])); std::swap(p,c);} return p[b.size()]; }
int main(int argc,char**argv){
  Reader r; if(!r.init("../app/src/main/assets/tables","../app/src/main/assets/words_en.txt")){printf("init failed\n");return 1;}
  double tot=0,err=0;
  for(int a=1;a<argc;a++){
    int w,h,c; unsigned char* g=stbi_load(argv[a],&w,&h,&c,1); if(!g){printf("load fail\n");continue;}
    auto t0=std::chrono::steady_clock::now();
    ReadResult res=r.read(g,w,h,w,Grade::Auto);
    double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t0).count();
    std::string tf=std::string(argv[a]); tf=tf.substr(0,tf.size()-4)+".txt"; std::ifstream f(tf); std::string expect; std::getline(f,expect);
    auto A=words(res.text), B=words(expect); int e=ed(A,B); tot+=B.size(); err+=e;
    printf("== %s %5.0fms score=%.2f %s%s%s wordacc=%.2f\n  -> %s\n", argv[a], ms, res.score, res.contracted?"g2":"g1", res.upsideDown?" upside-down":"", res.backSide?" back":"", 1.0-(double)e/B.size(), res.text.c_str());
    stbi_image_free(g);
  }
  printf("TOTAL word accuracy %.3f\n",1-err/tot);
}
