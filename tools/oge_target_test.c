#include <assert.h>
#include "../apps/common/game_engine/oge_target.h"

typedef struct { uint16_t p[6*4]; int acquired, submitted, rc; } mock;
static uint16_t *acquire(void *ctx, int *stride) {
    mock *m = ctx; ++m->acquired; *stride = 6; return m->p;
}
static int submit(void *ctx) { mock *m = ctx; ++m->submitted; return m->rc; }
int main(void) {
    mock m = {0};
    oge_ops ops = { acquire, submit };
    oge_target t = {.ops=&ops, .ctx=&m, .w=4, .h=4};
    uint16_t src[] = {1,2,99,3,4,99};
    assert(oge_end(&t) == -1);
    assert(oge_begin(&t));
    assert(!oge_begin(&t));
    assert(oge_tile(&t,src,3,1,1,2,2));
    assert(m.p[7]==1 && m.p[8]==2 && m.p[13]==3 && m.p[14]==4);
    assert(m.p[9]==0 && m.p[15]==0);
    assert(!oge_tile(&t,src,3,3,1,2,2));
    assert(!oge_tile(&t,src,1,0,0,2,2));
    assert(!oge_tile(&t,src,3,-1,0,2,2));
    assert(oge_end(&t)==0 && !t.active && !t.pixels && m.submitted==1);
    assert(!oge_tile(&t,src,3,0,0,2,2));
    assert(oge_begin(&t)); m.rc=-7;
    assert(oge_end(&t)==-7 && !t.active && !t.pixels);
    assert(oge_begin(&t)); oge_cancel(&t);
    assert(!t.active && m.submitted==2);
    assert(oge_begin(&t)); assert(oge_end(&t)==-7);
    return 0;
}
