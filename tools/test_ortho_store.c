#include "ortho_store.h"
#include <assert.h>
int main(void){
    assert(ortho_store_karting(true,"giltal.spacekarting","0.2.1"));
    assert(!ortho_store_karting(false,"giltal.spacekarting","0.2.1"));
    assert(!ortho_store_karting(true,"giltal.spacekarting","0.2.2"));
    assert(!ortho_store_karting(true,"mallow.spacekarting.ab","0.2.1"));
    assert(!ortho_store_karting(true,NULL,"0.2.1"));
    const uint8_t data[]={1,2,3,4,5};
    uint8_t buf[6]={0};
    ortho_image_reader_t m={.data=data,.size=sizeof(data)};
    assert(ortho_image_read(&m,buf,2)==2&&buf[0]==1&&buf[1]==2);
    assert(ortho_image_read(&m,buf,4)==0&&m.pos==2);
    assert(ortho_image_read(&m,buf+2,3)==3&&!memcmp(buf,data,5));
    assert(ortho_image_read(&m,buf,1)==0&&m.pos==5);
    FILE *f=tmpfile();assert(f);
    assert(fwrite(data,1,sizeof(data),f)==sizeof(data));rewind(f);
    ortho_image_reader_t disk={.file=f};
    assert(ortho_image_read(&disk,buf,5)==5&&!memcmp(buf,data,5));
    assert(ortho_image_read(&disk,buf,1)==0);fclose(f);
    puts("Store exact version selection and bounded flash/file readers: OK");
}
