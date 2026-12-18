/* native check of the 1.0.6 filter envelope: gcc -I core move/test/core_filter_env.c core/thump/*.c -lm (path of the include below: adjust to the checkout) */
#include "/home/user/efos-source/core/efs_core.c"
#include <stdio.h>
#include <math.h>
static double run(float amt, float sus, float hold, double *early, double *late){
    efs_init(44100.f);
    efs_set_param(0, EFS_FILT, 0.15f); efs_set_param(0, EFS_DECAY, 0.9f); efs_set_param(0, EFS_PITCH, 0.45f);
    efs_set_param(0, EFS_UF_AMT, amt); efs_set_param(0, EFS_UF_ATK, 0.f); efs_set_param(0, EFS_UF_DEC, 0.45f);
    efs_set_param(0, EFS_UF_SUS, sus); efs_set_param(0, EFS_UF_REL, 0.3f); efs_set_param(0, EFS_HOLD, hold);
    efs_set_param(0, EFS_NOISE, 0.f);
    efs_trigger(0, 1.f);
    double e=0,l=0; float prev=0; int blocks=0;
    for (int b=0;b<700;b++){ efs_render(64); float*o=efs_out_l(); double s=0; for(int i=0;i<64;i++){ s+=fabs(o[i]-prev); prev=o[i]; }
        if (b<60) e+=s; else if (b>=500 && b<560) l+=s; blocks++; }
    *early=e; *late=l; return e;
}
int main(void){ double e,l;
    run(0.5f,0.f,0.f,&e,&l); printf("AMT 0.5: early %.2f late %.2f\n",e,l);
    run(1.0f,0.f,0.f,&e,&l); printf("AMT 1.0: early %.2f late %.2f\n",e,l);
    run(0.0f,0.f,0.f,&e,&l); printf("AMT 0.0: early %.2f late %.2f\n",e,l);
    run(1.0f,0.6f,0.5f,&e,&l); printf("AMT 1.0 SUS .6 HOLD: early %.2f late %.2f\n",e,l);
    return 0; }
