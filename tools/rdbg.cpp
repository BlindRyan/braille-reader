#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#include "../app/src/main/cpp/reader.h"
#include <cstdio>
using namespace be;
int main(int argc,char**argv){ Reader r; r.init("../app/src/main/assets/tables","../app/src/main/assets/words_en.txt");
 int w,h,c; unsigned char*g=stbi_load(argv[1],&w,&h,&c,1); auto gr=decode(g,w,h,w);
 for(auto&G:gr){ printf("group %d lines %zu\n",G.group,G.lines.size()); for(int rot=0;rot<2;rot++){ auto L= rot?rotate180(G.lines):G.lines; std::string t=r.backTranslate(L,true); printf(" rot%d score %.2f: %s\n",rot,r.scoreText(t),t.c_str()); } } }
