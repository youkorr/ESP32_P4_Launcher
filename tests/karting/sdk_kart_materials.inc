/* Experimental planar UV and original procedural kart textures.
 * Only normal kart draws use this path; simulation, geometry and FX unchanged.
 * All texture/UV data stays alive through e3d_end, then freed at app exit.
 */
static uint8_t (*sdk_uv[MAX_KARTS][2])[2];
static uint16_t sdk_tex[MAX_KARTS][1360]; /* 32^2 + 16^2 + 8^2 + 4^2 */
static const unsigned sdk_mip_offset[4]={0,1024,1280,1344};
static void sdk_kart_uv_free(void)
{
    for(int k=0;k<MAX_KARTS;++k)
        for(int l=0;l<2;++l){
            if(sdk_uv[k][l])papp_free(sdk_uv[k][l]);
            sdk_uv[k][l]=NULL;
        }
}
static uint16_t sdk_rgb(unsigned r,unsigned g,unsigned b)
{
    return (uint16_t)(((r&248u)<<8)|((g&252u)<<3)|(b>>3));
}
static uint16_t sdk_avg(uint16_t a,uint16_t b,uint16_t c,uint16_t d)
{
    unsigned r=((a>>11)+(b>>11)+(c>>11)+(d>>11)+2)/4;
    unsigned g=(((a>>5)&63)+((b>>5)&63)+((c>>5)&63)+((d>>5)&63)+2)/4;
    unsigned bl=((a&31)+(b&31)+(c&31)+(d&31)+2)/4;
    return (uint16_t)((r<<11)|(g<<5)|bl);
}
bool sdk_kart_materials(e3d_t *e)
{
    for(int k=0;k<MAX_KARTS;++k){
        uint32_t color=k_drivers[k].body;
        unsigned r=(color>>16)&255u,g=(color>>8)&255u,b=color&255u;
        for(unsigned y=0;y<32;++y)for(unsigned x=0;x<32;++x){
            unsigned light=235u;
            if(x%8==0||y%16==0)light=92;
            else if(x%8==1||y%16==1)light=255;
            else if((x/8+y/16)&1u)light=205;
            if((x==4||x==27)&&(y==4||y==27))
                sdk_tex[k][y*32+x]=sdk_rgb(210,220,225);
            else
                sdk_tex[k][y*32+x]=sdk_rgb((r*light)/255,(g*light)/255,(b*light)/255);
        }
        for(unsigned level=1;level<4;++level){
            unsigned n=32u>>level,p=n*2;
            uint16_t *src=sdk_tex[k]+sdk_mip_offset[level-1];
            uint16_t *dst=sdk_tex[k]+sdk_mip_offset[level];
            for(unsigned y=0;y<n;++y)for(unsigned x=0;x<n;++x){
                unsigned i=2*y*p+2*x;
                dst[y*n+x]=sdk_avg(src[i],src[i+1],src[i+p],src[i+p+1]);
            }
        }
        e3d_material m={.width=32,.height=32,.levels=4,.filter=SDK_KART_FILTER,.emission=0};
        for(unsigned level=0;level<4;++level)m.pixels[level]=sdk_tex[k]+sdk_mip_offset[level];
        if(!e3d_material_set(e,(unsigned)k,&m))return false;
        for(int l=0;l<2;++l){
            const e3d_mesh *mesh=m_kart[k][l];
            if(!mesh||mesh->nverts<=0)return false;
            float xmin=mesh->pos[0][0],xmax=xmin,zmin=mesh->pos[0][2],zmax=zmin;
            for(int i=1;i<mesh->nverts;++i){
                xmin=fminf(xmin,mesh->pos[i][0]);xmax=fmaxf(xmax,mesh->pos[i][0]);
                zmin=fminf(zmin,mesh->pos[i][2]);zmax=fmaxf(zmax,mesh->pos[i][2]);
            }
            float dx=fmaxf(xmax-xmin,.001f),dz=fmaxf(zmax-zmin,.001f);
            sdk_uv[k][l]=papp_alloc((size_t)mesh->nverts*sizeof(*sdk_uv[k][l]),PAPP_MEM_LARGE,16);
            if(!sdk_uv[k][l])return false;
            for(int i=0;i<mesh->nverts;++i){
                sdk_uv[k][l][i][0]=(uint8_t)clampf((mesh->pos[i][0]-xmin)*255.f/dx,0,255);
                sdk_uv[k][l][i][1]=(uint8_t)clampf((mesh->pos[i][2]-zmin)*255.f/dz,0,255);
            }
        }
    }
    return true;
}
