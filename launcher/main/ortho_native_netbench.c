/* Experimental native LAN NetBench; enabled only by SD marker, no app ABI.
 * Same PLB1 handshake and PC timing as Workspace NetBench. Port 7262.
 * Portall-style 16 KiB PSRAM buffer, blocking sockets, core 1 priority 3.
 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <errno.h>
#include <unistd.h>
#include "lwip/sockets.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#define CHUNK 16384
static const char *TAG="ortho_native_net";
static bool io_all(int fd,void *buf,size_t len,bool tx){
    uint8_t *p=buf;
    int64_t end=esp_timer_get_time()+15000000;
    while(len && esp_timer_get_time()<end){
        int n=tx?send(fd,p,len,0):recv(fd,p,len,0);
        if(n<0 && errno==EINTR)continue;
        if(n<=0)return false;
        p+=n;len-=n;
    }
    return len==0;
}
static bool stream(int fd,uint8_t *buf,size_t len,bool tx){
    int64_t end=esp_timer_get_time()+30000000;
    while(len && esp_timer_get_time()<end){
        size_t n=len>CHUNK?CHUNK:len;
        if(!io_all(fd,buf,n,tx))return false;
        len-=n;
    }
    return len==0;
}
static void serve(int fd){
    struct timeval t={.tv_sec=3,.tv_usec=0};
    setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&t,sizeof(t));
    setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&t,sizeof(t));
    int yes=1;
    setsockopt(fd,IPPROTO_TCP,TCP_NODELAY,&yes,sizeof(yes));
    uint8_t h[8],b;
    if(!io_all(fd,h,8,false)||memcmp(h,"PLB1",4))return;
    uint32_t size=((uint32_t)h[4]<<24)|((uint32_t)h[5]<<16)|((uint32_t)h[6]<<8)|h[7];
    if(size!=16384 && size!=65536 && size!=262144 && size!=1048576 && size!=4194304)return;
    uint8_t *buf=heap_caps_malloc(CHUNK,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!buf)return;
    if(!io_all(fd,h,8,true))goto done;
    for(int i=0;i<10;i++)if(!io_all(fd,&b,1,false)||!io_all(fd,&b,1,true))goto done;
    int64_t start=esp_timer_get_time();
    if(!stream(fd,buf,size,false))goto done;
    ESP_LOGI(TAG,"RX %lu bytes %.3f Mbps",(unsigned long)size,(double)size*8/(esp_timer_get_time()-start));
    b='D';if(!io_all(fd,&b,1,true)||!io_all(fd,&b,1,false)||b!='U')goto done;
    memset(buf,0x5a,CHUNK);start=esp_timer_get_time();
    if(!stream(fd,buf,size,true))goto done;
    ESP_LOGI(TAG,"TX queued %lu bytes %.3f Mbps",(unsigned long)size,(double)size*8/(esp_timer_get_time()-start));
    if(io_all(fd,&b,1,false)&&b=='A')ESP_LOGI(TAG,"PC acknowledged TX; DMA free %u",(unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA));
done:
    heap_caps_free(buf);
}
static void native_task(void *arg){
    (void)arg;
    int fd=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
    if(fd<0)goto exit;
    int yes=1;setsockopt(fd,SOL_SOCKET,SO_REUSEADDR,&yes,sizeof(yes));
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_port=htons(7262),.sin_addr.s_addr=htonl(INADDR_ANY)};
    if(bind(fd,(struct sockaddr *)&addr,sizeof(addr))<0||listen(fd,1)<0){close(fd);goto exit;}
    ESP_LOGW(TAG,"native NetBench active on TCP 7262, trusted LAN only; remove SD marker to disable");
    for(;;){
        int c=accept(fd,NULL,NULL);
        if(c<0){vTaskDelay(pdMS_TO_TICKS(250));continue;}
        serve(c);close(c);
    }
exit:
    ESP_LOGE(TAG,"native listener failed");
    vTaskDelete(NULL);
}
void ortho_native_netbench_start(void){
    FILE *f=fopen("/sd/config/ortho_netbench.txt","r");
    if(!f)return;
    fclose(f);
    if(xTaskCreatePinnedToCore(native_task,"ortho_netbench",4096,NULL,3,NULL,1)!=pdPASS)
        ESP_LOGE(TAG,"native task allocation failed");
}
