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
static atomic_bool cancel, done, listening;
static bool quit, psram, quiet;
static unsigned renders;
static char status[96]="Connect Wi-Fi, then start";
static char address[48]="";
static char result[96]="";
static size_t sram_min, psram_min;
static double down, up;
static size_t rx_bytes, tx_bytes, total_bytes;
static int timeouts, last_error;
static const char *phase="idle";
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
static bool transfer(const papp_if_net_t *n,papp_sock_t *s,void *buf,size_t len,bool tx,bool payload) {
    unsigned char *p=buf;
    int64_t last=papp_time_us();
    while(len&&!stopped()) {
        int r=tx?n->send(s,p,len,1000):n->recv(s,p,len,1000);
        if(r==PAPP_E_TIMEOUT){
            papp_mutex_lock(lock);timeouts++;papp_mutex_unlock(lock);
            if(papp_time_us()-last>=12000000LL){last_error=r;return false;}
            papp_delay_ms(1);continue;
        }
        if(r<=0||(size_t)r>len){last_error=r<=0?r:PAPP_E_IO;return false;}
        last=papp_time_us();
        if(payload){
            papp_mutex_lock(lock);
            if(tx)tx_bytes+=(size_t)r;else rx_bytes+=(size_t)r;
            papp_mutex_unlock(lock);
        }
        p+=r;len-=(size_t)r;
    }
    if(len)last_error=PAPP_E_TIMEOUT;
    return len==0;
}
static bool stream(const papp_if_net_t *n,papp_sock_t *s,unsigned char *buf,size_t size,bool tx,double *rate) {
    size_t left=size; int64_t start=papp_time_us();
    while(left&&!stopped()) {
        size_t chunk=left>2048?2048:left;
        if(!transfer(n,s,buf,chunk,tx,true))return false;
        left-=chunk;
        if((left&16383u)==0)papp_delay_ms(1);
    }
    int64_t elapsed=papp_time_us()-start;
    if(left||elapsed<=0){last_error=PAPP_E_TIMEOUT;return false;}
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
    phase="network";last_error=PAPP_E_UNSUPPORTED;
    set_status("Starting network...");
    if(!n)goto end;
    last_error=n->up(15000);if(last_error!=PAPP_E_OK||stopped())goto end;
    papp_net_info_t info={0}; n->info(&info);
    papp_mutex_lock(lock);
    snprintf(address,sizeof(address),"%u.%u.%u.%u:%u",(unsigned)info.ip[0],(unsigned)info.ip[1],(unsigned)info.ip[2],(unsigned)info.ip[3],PORT);
    papp_mutex_unlock(lock);
    buf=papp_alloc(8192,psram?PAPP_MEM_LARGE:PAPP_MEM_FAST,64);
    if(!buf){phase="buffer";last_error=PAPP_E_NOMEM;goto end;}
    sample_mem();
    phase="listen";listener=n->socket(PAPP_SOCK_TCP,&err);
    if(!listener){last_error=err;goto end;}
    if((last_error=n->bind(listener,PORT))!=PAPP_E_OK||(last_error=n->listen(listener,1))!=PAPP_E_OK)goto end;
    set_status("Waiting for PC test (trusted LAN only)");
    atomic_store(&listening,true);
    deadline=papp_time_us()+60000000LL;
    while(!stopped()&&!peer){
        peer=n->accept(listener,NULL,1000,&err);
        if(!peer&&err!=PAPP_E_TIMEOUT)goto end;
    }
    if(!peer){last_error=err;goto end;}
    n->close(listener);listener=NULL;
    n->set_opt(peer,PAPP_SO_NODELAY,1);
    deadline=papp_time_us()+120000000LL;
    phase="header";unsigned char header[8];
    if(!transfer(n,peer,header,8,false,false))goto end;
    if(memcmp(header,"PLB1",4)){last_error=PAPP_E_ARG;goto end;}
    size_t size=((uint32_t)header[4]<<24)|((uint32_t)header[5]<<16)|((uint32_t)header[6]<<8)|header[7];
    if(size!=16384&&size!=65536&&size!=262144&&size!=MIB&&size!=4*MIB){last_error=PAPP_E_ARG;goto end;}
    papp_mutex_lock(lock);total_bytes=size;papp_mutex_unlock(lock);
    if(!transfer(n,peer,header,8,true,false))goto end;
    phase="ping";
    for(int i=0;i<10;i++){
        unsigned char ping;
        if(!transfer(n,peer,&ping,1,false,false)||!transfer(n,peer,&ping,1,true,false))goto end;
    }
    phase="RX";set_status("Download: PC to panel");
    if(!stream(n,peer,buf,size,false,&rx))goto end;
    papp_mutex_lock(lock);down=rx;papp_mutex_unlock(lock);
    phase="RX ACK";unsigned char mark='D';
    if(!transfer(n,peer,&mark,1,true,false))goto end;
    if(!transfer(n,peer,&mark,1,false,false))goto end;
    if(mark!='U'){last_error=PAPP_E_ARG;goto end;}
    memset(buf,0x5a,8192);
    phase="TX";set_status("Upload: panel to PC");
    if(!stream(n,peer,buf,size,true,&tx))goto end;
    papp_mutex_lock(lock);up=tx;papp_mutex_unlock(lock);
    phase="TX ACK";
    if(!transfer(n,peer,&mark,1,false,false))goto end;
    if(mark!='A'){last_error=PAPP_E_ARG;goto end;}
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
    char final[96];
    if(ok)snprintf(final,sizeof(final),"Complete - see PC result");
    else if(atomic_load(&cancel))snprintf(final,sizeof(final),"Cancelled");
    else snprintf(final,sizeof(final),"Failed: %s code %d",phase,last_error);
    papp_mutex_lock(lock);
    snprintf(result,sizeof(result),"SRAM min %u KiB | PSRAM min %u KiB",(unsigned)(sram_min/1024),(unsigned)(psram_min/1024));
    papp_mutex_unlock(lock);
    papp_log("netbench: %s RX=%u TX=%u target=%u timeouts=%d %s\n",final,(unsigned)rx_bytes,(unsigned)tx_bytes,(unsigned)total_bytes,timeouts,result);
    set_status(final);
    atomic_store(&done,true);
    return ok?0:1;
}
static void act(int id,int x) {
    (void)x;
    if(id==UI_ID_CLOSE){quit=true;atomic_store(&cancel,true);}
    if(id==2&&!worker)psram=!psram;
    if(id==3&&!worker)quiet=!quiet;
    if(id==1){
        if(worker){atomic_store(&cancel,true);return;}
        atomic_store(&cancel,false);atomic_store(&done,false);atomic_store(&listening,false);renders=0;
        papp_mutex_lock(lock);down=up=0;rx_bytes=tx_bytes=total_bytes=0;timeouts=0;result[0]=address[0]=0;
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
    bool frozen=false;
    while(!quit&&!papp_exit_requested()){
        if(worker&&atomic_load(&done)){papp_thread_join(worker,PAPP_WAIT_FOREVER,NULL);worker=NULL;}
        ui_touch(surface,act);
        if(!worker)frozen=false;
        if(worker&&quiet&&frozen){papp_delay_ms(50);continue;}
        bool freeze_after=worker&&quiet&&atomic_load(&listening);
        char st[96],ip[48],mem[96],rate[96],progress[96];
        papp_mutex_lock(lock);
        snprintf(st,sizeof(st),"%s",status);snprintf(ip,sizeof(ip),"%s",address);snprintf(mem,sizeof(mem),"%s",result);
        snprintf(rate,sizeof(rate),"RX %.2f Mbps | TX queued %.2f Mbps",down,up);
        snprintf(progress,sizeof(progress),"RX %u / TX %u / target %u KiB | TO %d",(unsigned)(rx_bytes/1024),(unsigned)(tx_bytes/1024),(unsigned)(total_bytes/1024),timeouts);
        papp_mutex_unlock(lock);
        ui_begin(surface);ui_bar("Workspace NetBench",NULL,0,0,"Local TCP | v0.1.2",C_GREEN,false);
        ui_text_c(ui_med,400,145,freeze_after?"Ready - display frozen until result":st,C_TEXT);
        ui_text_c(ui_large,400,215,ip[0]?ip:"Ready",C_OUT);
        ui_text_c(ui_med,400,280,rate,C_TEXT);
        ui_text_c(ui_small,400,310,mem,C_DIM);
        ui_text_c(ui_small,400,345,progress,C_OUT);
        char mode[80];snprintf(mode,sizeof(mode),"UI: %s | Active test draws: %u",quiet?"FROZEN":"LIVE",renders);
        ui_text_c(ui_small,400,375,mode,C_DIM);
        ui_button(20,410,260,56,worker?"Cancel":"Start LAN test",worker?C_RED:C_BLUE,1);
        if(!worker){
            ui_button(290,410,235,56,psram?"I/O: PSRAM":"I/O: SRAM",C_RAISED,2);
            ui_button(535,410,245,56,quiet?"UI: FROZEN":"UI: LIVE",C_RAISED,3);
        }
        ui_end(surface);
        if(worker)renders++;
        if(freeze_after)frozen=true;
        papp_delay_ms(50);
    }
    atomic_store(&cancel,true);
    if(worker)papp_thread_join(worker,PAPP_WAIT_FOREVER,NULL);
    papp_disp_surface_destroy(surface);papp_mutex_destroy(lock);return 0;
}
