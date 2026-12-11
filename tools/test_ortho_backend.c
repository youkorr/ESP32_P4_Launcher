#include "ortho_backend.h"
#include <assert.h>
int main(void){
    char path[80];
    assert(ortho_backend_path("/sd/apps/kart/kart.papp",path,sizeof(path)));
    assert(!strcmp(path,"/sd/apps/kart/kart.papp.ortho"));
    assert(!ortho_backend_path("kart.papp.ortho",path,sizeof(path)));
    assert(!ortho_backend_path("kart.papp",path,6));
    assert(ortho_backend_match("mallow.kart","1.0.0","mallow.kart","1.0.0"));
    assert(!ortho_backend_match("mallow.kart","1.0.0","giltal.kart","1.0.0"));
    assert(!ortho_backend_match("mallow.kart","1.0.0","mallow.kart","1.0.1"));
    assert(!ortho_backend_match("","1.0.0","","1.0.0"));
    puts("Alternate backend naming and identity checks: OK");
}
