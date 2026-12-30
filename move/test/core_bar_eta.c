/* native check of efs_bar_eta (1.0.8): the staged preset applies in the block holding the bar line */
#include "/home/user/efos-source/core/efs_core.c"
#include <stdio.h>
int main(void){
    efs_init(44100.f); efs_set_bpm(120.f); efs_play(1);
    long n=0; int lastbar=-1, bad=0, bars=0; double eta=-1;
    for(int b=0;b<44100*20/16;b++){
        double e=efs_bar_eta(); efs_render(16); n+=16;
        int bar = gpos>=0 ? gpos>>4 : -1;
        if(bar!=lastbar && lastbar>=0){ /* bar line crossed in this block: previous eta must be <= 16 */ if(e>16.0+1 || e<0){bad++; printf("bar %d eta before %.1f\n",bar,e);} bars++; }
        lastbar=bar; (void)eta;
    }
    printf("bars %d bad %d\n",bars,bad); return bad!=0; }
