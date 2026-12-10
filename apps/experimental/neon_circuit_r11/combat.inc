/* R11 original autonomous combat-racing demonstrator.
 * 240-triangle closed ship, smoothed normals, analytic antialiased rails,
 * depth-tested 3D target, laser and explosion. No proprietary assets. */
typedef struct { e3d_mesh *ship,*ring,*beam,*spark; } r11_assets;
typedef struct { e3d_mesh *m; int nv,nt; } builder_t;
static void tri(builder_t *b,int a,int c,int d,uint32_t col){
    e3d_tri *t=&b->m->tris[b->nt++];
    t->v[0]=a;t->v[1]=c;t->v[2]=d;t->r=col>>16;t->g=col>>8;t->b=col;
}
static void vertex(builder_t *b,float x,float y,float z){
    float *p=b->m->pos[b->nv++];p[0]=x;p[1]=y;p[2]=z;
}
/* Cross sections along x: center y, half-height, half-width.
 * Each closed component has two capped ends and smooth side normals. */
typedef struct {float x,y,h,w;} section_t;
static void loft(builder_t *b,const section_t *s,int nr,int n,float z0,
                 uint32_t side,uint32_t top,uint32_t rear,uint32_t front){
    int base=b->nv;
    for(int i=0;i<nr;++i)for(int j=0;j<n;++j){
        float a=6.28318530718f*j/n;
        vertex(b,s[i].x,s[i].y+s[i].h*cosf(a),z0+s[i].w*sinf(a));
    }
    for(int i=0;i<nr-1;++i)for(int j=0;j<n;++j){
        int k=(j+1)%n,a=base+i*n+j,c=base+i*n+k,d=a+n,f=c+n;
        uint32_t col=(j<n/4||j>=3*n/4)?top:side;
        tri(b,a,c,d,col);tri(b,c,f,d,col);
    }
    int cap=b->nv;vertex(b,s[0].x,s[0].y,z0);
    vertex(b,s[nr-1].x,s[nr-1].y,z0);
    for(int j=0;j<n;++j){
        int k=(j+1)%n;
        tri(b,cap,base+k,base+j,rear);
        tri(b,cap+1,base+(nr-1)*n+j,base+(nr-1)*n+k,front);
    }
}
static e3d_mesh *ship(void){
    /* 120 hull + 48 canopy + 48 engines + 24 cannon = 240 triangles.
     * Each engine uses two 6-sided cross sections; hull is 12-sided. */
    e3d_mesh *m=e3d_mesh_create(130,240);
    if(!m)return NULL;
    builder_t b={m,0,0};
    const section_t hull[]={
        {-2.25f,-.04f,.23f,.80f},{-1.55f,-.03f,.42f,1.30f},
        {-.45f,-.02f,.43f,1.52f},{.88f,.0f,.30f,.80f},{2.50f,0,.10f,.12f}};
    const section_t glass[]={
        {-.85f,.36f,.15f,.34f},{-.12f,.49f,.31f,.43f},{.85f,.28f,.12f,.25f}};
    const section_t engine[]={{-2.47f,-.10f,.29f,.30f},{-1.38f,-.10f,.34f,.34f}};
    const section_t gun[]={{1.12f,-.22f,.13f,.13f},{2.83f,-.18f,.09f,.09f}};
    loft(&b,hull,5,12,0,0x446a88,0xc0c9d2,0x273440,0xe6edf2);
    loft(&b,glass,3,8,0,0x174c66,0x469fc1,0x15344a,0x2d6c90);
    loft(&b,engine,2,6,-.72f,0x343b49,0x707b87,0x187c9a,0x445360);
    loft(&b,engine,2,6,.72f,0x343b49,0x707b87,0x187c9a,0x445360);
    loft(&b,gun,2,6,0,0x495867,0x98b7cf,0x32465b,0x63f9ff);
    if(b.nv!=m->nverts||b.nt!=m->ntris){e3d_mesh_free(m);return NULL;}
    e3d_mesh_finish(m,68.f);
    return m;
}
/* Torus in YZ plane (viewed along flight axis), 16x6 = 192 tris. */
static e3d_mesh *ring(void){
    const int n=16,k=6;
    e3d_mesh *m=e3d_mesh_create(n*k,2*n*k);
    if(!m)return NULL;
    builder_t b={m,0,0};
    for(int i=0;i<n;++i)for(int j=0;j<k;++j){
        float a=6.28318530718f*i/n,c=6.28318530718f*j/k;
        float r=.95f+.17f*cosf(c);
        vertex(&b,.17f*sinf(c),r*cosf(a),r*sinf(a));
    }
    for(int i=0;i<n;++i)for(int j=0;j<k;++j){
        int a=i*k+j,c=((i+1)%n)*k+j,d=i*k+(j+1)%k,f=((i+1)%n)*k+(j+1)%k;
        uint32_t col=(i%4==0)?0xece7c1:0xef8d2d;
        tri(&b,a,c,d,col);tri(&b,d,c,f,col);
    }
    e3d_mesh_finish(m,75.f);return m;
}
static e3d_mesh *beam_mesh(void){
    e3d_mesh *m=e3d_mesh_create(14,24);if(!m)return NULL;
    builder_t b={m,0,0};
    const section_t s[]={{0,0,1,1},{1,0,1,1}};
    loft(&b,s,2,6,0,0x84faff,0xefffff,0xffffff,0xffffff);
    e3d_mesh_finish(m,45.f);return m;
}
static bool assets_open(r11_assets *a){
    a->ship=ship();a->ring=ring();a->beam=beam_mesh();
    a->spark=e3d_mesh_sphere(1.f,8,4,255,190,75);
    return a->ship&&a->ring&&a->beam&&a->spark;
}
static void assets_close(r11_assets *a){
    if(a->ship)e3d_mesh_free(a->ship);
    if(a->ring)e3d_mesh_free(a->ring);
    if(a->beam)e3d_mesh_free(a->beam);
    if(a->spark)e3d_mesh_free(a->spark);
}
/* These API calls construct matrices, not accumulate. Compose T*R*S. */
static void model(e3d_mat *out,float x,float y,float z,float sx,float sy,float sz,float roll){
    e3d_mat r,s;
    e3d_move(out,x,y,z);
    e3d_rotate(&r,roll,0,0);
    e3d_scale(&s,sx,sy,sz);
    e3d_mul(out,&r);e3d_mul(out,&s);
}
#ifdef R11_HOST
static bool model_test(void){
    e3d_mat m;model(&m,7.f,-1.f,2.f,.13f,.22f,.22f,90.f);
    float v[3]={1,1,0};e3d_apply(&m,v);
    return fabsf(v[0]-7.13f)<.0001f && fabsf(v[1]+1.f)<.0001f && fabsf(v[2]-1.78f)<.0001f;
}
#endif
static void object(e3d_t *e,const e3d_mesh *m,float x,float y,float z,
                   float sx,float sy,float sz,float roll,uint32_t flags,int32_t col){
    e3d_object o;e3d_object_init(&o,m);
    model(&o.m,x,y,z,sx,sy,sz,roll);
    o.flags=E3D_NO_SHADOW|flags;o.color=col;e3d_draw(e,&o);
}
/* Align closed beam along segment. The torus, pulse and debris use the
 * engine's normal depth test, not a screen-space overlay. */
static void laser(e3d_t *e,const e3d_mesh *m,const float a[3],const float b[3]){
    float dx=b[0]-a[0],dy=b[1]-a[1],dz=b[2]-a[2];
    float len=sqrtf(dx*dx+dy*dy+dz*dz);
    if(len<.001f)return;
    float ux=dx/len,uy=dy/len,uz=dz/len;
    float inv=1.f/sqrtf(ux*ux+uz*uz);
    float zx=-uz*inv,zz=ux*inv;
    float yx=-uy*zz,yy=ux*zz-uz*zx,yz=uy*zx;
    e3d_object o;e3d_object_init(&o,m);
    o.m.m[0][0]=dx;o.m.m[1][0]=dy;o.m.m[2][0]=dz;
    o.m.m[0][1]=yx*.065f;o.m.m[1][1]=yy*.065f;o.m.m[2][1]=yz*.065f;
    o.m.m[0][2]=zx*.065f;o.m.m[1][2]=0;o.m.m[2][2]=zz*.065f;
    for(int j=0;j<3;++j)o.m.m[j][3]=a[j];
    o.flags=E3D_NO_SHADOW|E3D_UNLIT|E3D_DOUBLE_SIDED;e3d_draw(e,&o);
}
static void combat(e3d_t *e,const r11_assets *a,int frame,float camera_z){
    int phase=frame%100,cycle=frame/100;
    float tx=24.f-phase*.095f,ty=.12f,tz=1.6f*sinf(cycle*1.73f+.5f);
    float sz=camera_z+.85f*sinf(frame*.026f),sy=-1.24f;
    const float ship_x=9.0f;
    /* Camera is behind and above the ship, exposing its canopy and twin engines. */
    float roll=9.f*sinf(frame*.026f);
    object(e,a->ship,ship_x,sy,sz,1,1,1,roll,0,-1);
    e3d_mat ship_model;model(&ship_model,ship_x,sy,sz,1,1,1,roll);
    /* One smaller escort to avoid occluding the target. */
    object(e,a->ship,17.f,-1.0f,-2.5f+.35f*sinf(frame*.03f),.65f,.65f,.65f,-7,0,-1);
    /* Unlit cyan engine cores, small and depth-tested. Rotate their offsets
     * with the same roll as the hull. */
    for(int j=-1;j<=1;j+=2){
        float core[3]={-2.50f,-.10f,j*.72f};
        e3d_apply(&ship_model,core);
        object(e,a->spark,core[0],core[1],core[2],.075f,.15f,.15f,roll,E3D_UNLIT,0x51e9ff);
    }
    if(phase<50){
        object(e,a->ring,tx,ty,tz,1,1,1,frame*2.f,0,-1);
        object(e,a->spark,tx,ty,tz,.28f,.28f,.28f,0,E3D_UNLIT,0xffcb45);
    }
    if(phase>=36&&phase<50){
        float muzzle[3]={2.83f,-.18f,0.f},target[3]={tx,ty,tz};
        e3d_apply(&ship_model,muzzle);
        float f=(phase-36)/13.f,back=fmaxf(0.f,f-.24f);
        float p[3],q[3];for(int j=0;j<3;++j){
            p[j]=muzzle[j]+(target[j]-muzzle[j])*back;
            q[j]=muzzle[j]+(target[j]-muzzle[j])*f;
        }
        laser(e,a->beam,p,q);
    }
    if(phase>=50&&phase<77){
        float age=(phase-50)/27.f,ex=24.f-49*.095f;
        float size=.22f+age*1.35f;
        int red=255-(int)(age*85),green=220-(int)(age*155),blue=100-(int)(age*90);
        int32_t col=(red<<16)|(green<<8)|blue;
        if(age<.38f)object(e,a->spark,ex,ty,tz,size,size,size,0,E3D_UNLIT,col);
        object(e,a->ring,ex,ty,tz,.25f,size,size,frame*3.f,E3D_UNLIT,col);
        for(int i=0;i<8;++i){
            float angle=i*.7853981634f+cycle*.31f,d=.2f+age*2.15f;
            float r=.13f*(1.f-age)+.025f;
            object(e,a->spark,ex+age*(i%3-1),ty+d*cosf(angle),tz+d*sinf(angle),r,r,r,0,E3D_UNLIT,col);
        }
    }
}
