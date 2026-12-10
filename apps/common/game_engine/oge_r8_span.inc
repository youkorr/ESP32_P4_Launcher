/* R8 exact 32-bit depth test, with optional vector RGB565 packing.
 * Included only in the two ISA-specific translation units.
 * Scalar prefix/tail handled by the caller. 16-byte aligned z required.
 * All vector register state is local to one asm block.
 * RGB channels remain 16.16; z remains signed 2.30.
 */
static inline uint16_t r8_pack(int32_t r,int32_t g,int32_t b)
{
    return (uint16_t)(((r>>8)&0xf800)|((g>>13)&0x07e0)|(b>>19));
}

E3D_FAST static void r8_span(int32_t *z, uint16_t *c, int n,
                            int32_t w, int32_t dw,
                            int32_t r, int32_t g, int32_t b,
                            int32_t dr, int32_t dg, int32_t db)
{
    for (int i=0;i<n;i+=4) {
        int32_t incoming[4] __attribute__((aligned(16))) = {w,w+dw,w+dw+dw,w+dw+dw+dw};
        uint32_t mask[4] __attribute__((aligned(16)));
        register int32_t *pz __asm__("a2") = z+i;
        register const int32_t *pw __asm__("a3") = incoming;
        register uint32_t *pm __asm__("a4") = mask;
        __asm__ volatile(
            "esp.vld.128.ip q0, %[z], 0\n\t"
            "esp.vld.128.ip q1, %[w], 0\n\t"
            "esp.vcmp.gt.s32 q2, q1, q0\n\t"
            "esp.vmax.s32 q0, q1, q0\n\t"
            "esp.vst.128.ip q0, %[z], 0\n\t"
            "esp.vst.128.ip q2, %[m], 0"
            : [z] "+r"(pz), [w] "+r"(pw), [m] "+r"(pm)
            : : "memory");
        if (mask[0]|mask[1]|mask[2]|mask[3]) {
#ifdef R8_VECTOR_RGB
            /* The three channel shifts are exact unsigned shifts because
             * span_c guarantees nonnegative in-range RGB channels. */
            int32_t rr[4] __attribute__((aligned(16)))={r,r+dr,r+dr+dr,r+dr+dr+dr};
            int32_t gg[4] __attribute__((aligned(16)))={g,g+dg,g+dg+dg,g+dg+dg+dg};
            int32_t bb[4] __attribute__((aligned(16)))={b,b+db,b+db+db,b+db+db+db};
            uint32_t rgb[4] __attribute__((aligned(16)));
            static const uint32_t masks[8] __attribute__((aligned(16)))={
                0xf800,0xf800,0xf800,0xf800,0x07e0,0x07e0,0x07e0,0x07e0};
            register const int32_t *pr __asm__("a2")=rr;
            register const int32_t *pg __asm__("a3")=gg;
            register const int32_t *pb __asm__("a4")=bb;
            register const uint32_t *pk __asm__("a5")=masks;
            register uint32_t *po __asm__("a1")=rgb;
            register int sh __asm__("a0");
            __asm__ volatile(
                "esp.vld.128.ip q0, %[r], 0\n\t"
                "esp.vld.128.ip q1, %[g], 0\n\t"
                "esp.vld.128.ip q2, %[b], 0\n\t"
                "esp.vld.128.ip q3, %[k], 16\n\t"
                "esp.vld.128.ip q4, %[k], 0\n\t"
                "li %[sh], 8\n\t"
                "esp.movx.w.sar %[sh]\n\t"
                "esp.vsr.u32 q0, q0\n\t"
                "li %[sh], 13\n\t"
                "esp.movx.w.sar %[sh]\n\t"
                "esp.vsr.u32 q1, q1\n\t"
                "li %[sh], 19\n\t"
                "esp.movx.w.sar %[sh]\n\t"
                "esp.vsr.u32 q2, q2\n\t"
                "esp.andq q0, q0, q3\n\t"
                "esp.andq q1, q1, q4\n\t"
                "esp.orq q0, q0, q1\n\t"
                "esp.orq q0, q0, q2\n\t"
                "esp.vst.128.ip q0, %[o], 0"
                : [r] "+r"(pr), [g] "+r"(pg), [b] "+r"(pb), [k] "+r"(pk), [o] "+r"(po), [sh] "=&r"(sh)
                : : "memory");
            for(int j=0;j<4;++j) if(mask[j]) c[i+j]=(uint16_t)rgb[j];
#else
            if(mask[0])c[i]=r8_pack(r,g,b);
            if(mask[1])c[i+1]=r8_pack(r+dr,g+dg,b+db);
            if(mask[2])c[i+2]=r8_pack(r+dr+dr,g+dg+dg,b+db+db);
            if(mask[3])c[i+3]=r8_pack(r+dr+dr+dr,g+dg+dg+dg,b+db+db+db);
#endif
        }
        /* Avoid an unused overflowing final increment. */
        if(i+4<n) {
            w=incoming[3]+dw;
            r+=4*dr;g+=4*dg;b+=4*db;
        }
    }
}

/* Called on the actual chip before accepting the kernel. Mixed coverage,
 * ties, negative depths, positive and negative gradients, all reject/pass. */
static bool r8_span_check(void)
{
    int32_t z[32] __attribute__((aligned(16)));
    int32_t ref[32];
    uint16_t c[32], expected[32];
    for(int t=0;t<256;++t){
        int32_t w=(t&2)?-20000-t*91:20000+t*91, dw=(t%17-8)*31;
        int32_t r=(t&1)?16000000:2000, dr=(t&1)?-220000:220000;
        int32_t g=5000000, dg=(t%9-4)*10000;
        int32_t b=10000000, db=(t%7-3)*10000;
        for(int i=0;i<32;++i){
            int d=(t%5==0)?-100:(t%5==1)?100:(i%4-2)*100;
            z[i]=ref[i]=w+i*dw+d;
            c[i]=expected[i]=(uint16_t)(i*713+t);
            if(w+i*dw>ref[i]){
                ref[i]=w+i*dw;
                expected[i]=r8_pack(r+i*dr,g+i*dg,b+i*db);
            }
        }
        r8_span(z,c,32,w,dw,r,g,b,dr,dg,db);
        for(int i=0;i<32;++i)if(z[i]!=ref[i]||c[i]!=expected[i])return false;
    }
    return true;
}
