/* Independent LAN diagnostic for Launcher v0.41.1; no Workspace code. */
#include "papp/papp.h"
#include "edu_ui.h"
#include <stdio.h>
#include <string.h>
#include <stdatomic.h>

PAPP_MANIFEST(.id="tool.workspace_netbench",.name="Workspace NetBench",.version=PAPP_APP_VERSION,.main_stack=16384);
#define PORT 7261
#define MIB (1024u*1024u)
static papp_mutex_t *lock;
static papp_thread_t *worker;
static atomic_bool cancel, done;
static bool quit, psram;
static char status[96]="Connect Wi-Fi, then start";
static char address[48]="";
static char result[96]="";
static size_t sram_min, psram_min;
static double down, up;
static int64_t deadline;
static void set_status(const char *s) {
    papp_mutex_lock(lock); snprintf(status,sizeof(status),"%s",s); papp_mutex_unlock(lock);
}
static bool stopped(void) {
    return atomic_load(&cancel)||papp_exit_requested()||papp_time_us()>deadline;
}
static void sample_mem(void) {
    size_t a=papp_mem_free_size(PAPP_MEM_FAST), b=papp_mem_free_size(PAPP_MEM_LARGE);
    papp_mutex_lock(lock); if(a<sram_min)sram_min=a; if(b<psram_min)psram_min=b; papp_mutex_unlock(lock);
}
static bool transfer(const papp_if_net_t *n,papp_sock_t *s,void *buf,size_t len,bool tx) {
    unsigned char *p=buf;
    while(len&&!stopped()) {
        int r=tx?n->send(s,p,len,2000):n->recv(s,p,len,2000);
        if(r==PAPP_E_TIMEOUT)continue;
        if(r<=0||(size_t)r>len)return false;
        p+=r;len-=(size_t)r;
    }
    return len==0;
}
static bool stream(const papp_if_net_t *n,papp_sock_t *s,unsigned char *buf,size_t size,bool tx,double *rate) {
    size_t left=size; int64_t start=papp_time_us();
    while(left&&!stopped()) {
        size_t chunk=left>8192?8192:left;
        if(!transfer(n,s,buf,chunk,tx))return false;
        left-=chunk; if((left&65535u)==0)sample_mem();
    }
    int64_t elapsed=papp_time_us()-start;
    if(left||elapsed<=0)return false;
    *rate=(double)size*8.0/(double)elapsed;
    return true;
}
static int run(void *arg) {
    (void)arg;
    const papp_if_net_t *n=papp_net();
    papp_sock_t *listener=NULL,*peer=NULL;
    unsigned char *buf=NULL;
    bool ok=false; int err=0; double rx=0,tx=0;
    deadline=papp_time_us()+120000000LL;
    set_status("Starting network...");
    if(!n||n->up(15000)!=PAPP_E_OK||stopped())goto end;
    papp_net_info_t info={0}; n->info(&info);
    papp_mutex_lock(lock);
    snprintf(address,sizeof(address),"%u.%u.%u.%u:%u",(unsigned)info.ip[0],(unsigned)info.ip[1],(unsigned)info.ip[2],(unsigned)info.ip[3],PORT);
    papp_mutex_unlock(lock);
    buf=papp_alloc(8192,psram?PAPP_MEM_LARGE:PAPP_MEM_FAST,64);
    if(!buf){set_status("Selected I/O buffer unavailable");goto end;}
    sample_mem();
    listener=n->socket(PAPP_SOCK_TCP,&err);
    if(!listener||n->bind(listener,PORT)!=PAPP_E_OK||n->listen(listener,1)!=PAPP_E_OK)goto end;
    set_status("Waiting for PC test (trusted LAN only)");
    deadline=papp_time_us()+60000000LL;
    while(!stopped()&&!peer){
        peer=n->accept(listener,NULL,1000,&err);
        if(!peer&&err!=PAPP_E_TIMEOUT)goto end;
    }
    if(!peer)goto end;
    n->close(listener);listener=NULL;
    n->set_opt(peer,PAPP_SO_NODELAY,1);
    deadline=papp_time_us()+120000000LL;
    unsigned char header[8];
    if(!transfer(n,peer,header,8,false)||memcmp(header,"PLB1",4))goto end;
    size_t size=((uint32_t)header[4]<<24)|((uint32_t)header[5]<<16)|((uint32_t)header[6]<<8)|header[7];
    if(size!=MIB&&size!=4*MIB)goto end;
    if(!transfer(n,peer,header,8,true))goto end;
    for(int i=0;i<10;i++){
        unsigned char ping;
        if(!transfer(n,peer,&ping,1,false)||!transfer(n,peer,&ping,1,true))goto end;
    }
    set_status("Download: PC to panel");
    if(!stream(n,peer,buf,size,false,&rx))goto end;
    unsigned char mark='D';
    if(!transfer(n,peer,&mark,1,true))goto end;
    if(!transfer(n,peer,&mark,1,false)||mark!='U')goto end;
    memset(buf,0x5a,8192);
    set_status("Upload: panel to PC");
    if(!stream(n,peer,buf,size,true,&tx))goto end;
    if(!transfer(n,peer,&mark,1,false)||mark!='A')goto end;
    sample_mem();
    papp_mutex_lock(lock); down=rx;up=tx;
    snprintf(result,sizeof(result),"SRAM min %u KiB | PSRAM min %u KiB",(unsigned)(sram_min/1024),(unsigned)(psram_min/1024));
    papp_mutex_unlock(lock);
    papp_log("workspace_netbench: bytes=%u rx=%.3f tx_enqueue=%.3f Mbps %s\n",(unsigned)size,rx,tx,result);
    ok=true;
end:
    if(peer)n->close(peer);
    if(listener)n->close(listener);
    if(buf)papp_free(buf);
    set_status(ok?"Complete - PC reports end-to-end rates":atomic_load(&cancel)?"Cancelled":"Failed / timeout - retry");
    atomic_store(&done,true);
    return ok?0:1;
}
static void act(int id,int x) {
    (void)x;
    if(id==UI_ID_CLOSE){quit=true;atomic_store(&cancel,true);}
    if(id==2&&!worker)psram=!psram;
    if(id==1){
        if(worker){atomic_store(&cancel,true);return;}
        atomic_store(&cancel,false);atomic_store(&done,false);
        papp_mutex_lock(lock);down=up=0;result[0]=address[0]=0;
        sram_min=papp_mem_free_size(PAPP_MEM_FAST);psram_min=papp_mem_free_size(PAPP_MEM_LARGE);papp_mutex_unlock(lock);
        papp_thread_cfg_t cfg={.name="ws_netbench",.stack_size=8192,.prio=PAPP_PRIO_NORMAL,.core=-1};
        worker=papp_thread_create(run,NULL,&cfg);
        if(!worker)set_status("Unable to start worker");
    }
}
int main(int argc,char **argv){
    (void)argc;(void)argv;
    lock=papp_mutex_create(false);if(!lock)return 1;
    papp_surface_t *surface=ui_open();
    if(!surface){papp_mutex_destroy(lock);return 1;}
    ui_touch_reset();papp_input_flush();
    while(!quit&&!papp_exit_requested()){
        if(worker&&atomic_load(&done)){papp_thread_join(worker,PAPP_WAIT_FOREVER,NULL);worker=NULL;}
        ui_touch(surface,act);
        char st[96],ip[48],mem[96],rate[96];
        papp_mutex_lock(lock);
        snprintf(st,sizeof(st),"%s",status);snprintf(ip,sizeof(ip),"%s",address);snprintf(mem,sizeof(mem),"%s",result);
        snprintf(rate,sizeof(rate),"RX %.2f Mbps | TX queued %.2f Mbps",down,up);
        papp_mutex_unlock(lock);
        ui_begin(surface);ui_bar("Workspace NetBench",NULL,0,0,"Local TCP | v0.1",C_GREEN,false);
        ui_text_c(ui_med,400,145,st,C_TEXT);
        ui_text_c(ui_large,400,215,ip[0]?ip:"Ready",C_OUT);
        ui_text_c(ui_med,400,280,rate,C_TEXT);
        ui_text_c(ui_small,400,330,mem,C_DIM);
        ui_text_c(ui_small,400,365,"Use PC script: netbench.py bench <panel IP>",C_DIM);
        ui_button(40,410,340,56,worker?"Cancel":"Start LAN test",worker?C_RED:C_BLUE,1);
        if(!worker)ui_button(420,410,340,56,psram?"I/O: PSRAM":"I/O: SRAM",C_RAISED,2);
        ui_end(surface);papp_delay_ms(50);
    }
    atomic_store(&cancel,true);
    if(worker)papp_thread_join(worker,PAPP_WAIT_FOREVER,NULL);
    papp_disp_surface_destroy(surface);papp_mutex_destroy(lock);return 0;
}
