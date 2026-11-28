#ifndef LD_FX_H
#define LD_FX_H

#include "ld.h"

typedef struct {
  float drive;     /* tape/tube saturation */
  float comp;      /* bus compression */
  float low;       /* low shelf */
  float high;      /* high shelf */
  float space;     /* room reverb */
  float delay;     /* ping-pong echo */
  float width;     /* stereo width */
  float master;    /* output level */
} ld_fx_ctrl;

void ld_fx_init(float sr);
void ld_fx_process(float *l, float *r, int n, const ld_fx_ctrl *c);

#endif
