/* native check of the 1.0.7 TURING+ live hit: gcc -I core move/test/core_live_hit.c core/thump/*.c -lm (path of the include below: adjust to the checkout) */
#include "/home/user/efos-source/core/efs_core.c"
#include <stdio.h>
#include <math.h>
int main(void){
    efs_init(44100.f); efs_set_bpm(120.f); efs_set_param(0, EFS_DECAY, 0.2f);
    efs_set_steps(0,0,0,0,0);
    efs_play(1);
    long total=0; double stepS=44100.0*60/120/4;
    /* run until track 0 is at step 5, 0.6 into it */
    while (!(tr[0].pos==5 && (1.0 - tr[0].count/ (tr[0].sdur>1?tr[0].sdur:stepS)) > 0.6)) { efs_render(16); total+=16; if (total>44100*20) break; }
    efs_live_hit(0, 0.5f, 0.f);
    printf("live: n=%d t=%d step=%d off=%d vel=%d  (pos %d)\n", efs_live_get(0), efs_live_get(1), efs_live_get(2), efs_live_get(3), efs_live_get(4), tr[0].pos);
    efs_live_hit(0, 1.0f, 0.5f);   /* second hit, quantize 50% at the same instant */
    printf("live2: step=%d off=%d vel=%d\n", efs_live_get(2), efs_live_get(3), efs_live_get(4));
    /* next loop: find when the hit sounds: record sample index of first nonzero after step 5 start */
    long n=0; int hits=0; long first=-1; int lastpos=-1; long startOfStep5=-1;
    for (int b=0;b<44100*6/16;b++){ efs_render(16); n+=16; int h=efs_hits(); if (tr[0].pos==5 && lastpos!=5) startOfStep5=n; lastpos=tr[0].pos;
        if (h&1) { hits++; if (startOfStep5>=0) printf("hit %d at %.3f steps after start of step 5 (pos %d)\n", hits, (double)(n-startOfStep5)/stepS, tr[0].pos); } }
    return 0; }
