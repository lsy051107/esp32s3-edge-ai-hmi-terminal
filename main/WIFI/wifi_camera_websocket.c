#include "wifi_camera_websocket.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "ui_camera.h"
#include "ai_detect.h"

#include <string.h>
#include <stdlib.h>
#include <stdbool.h>
#include <unistd.h>
#include "lwip/sockets.h"

#define TAG "CAM_WS"

#define WS_MAX_CLIENTS    4  /*最多同时观看的客户端数*/
#define WS_JPEG_QUALITY   60 /*frame2jpg质量(1~100)，60兼顾清晰度与单帧体积，避免撑爆TCP缓冲*/
#define WS_MAX_FRAME_SIZE    (64 *1024)/*单帧最大字节数  64k*/


/*每个websocket客户端的状态*/
typedef struct
{
    int     fd;
    bool  busy;
    bool active;
}ws_client_t;

static httpd_handle_t s_server  =NULL;
static ws_client_t s_clients[WS_MAX_CLIENTS];
static size_t  s_client_count=0;

static SemaphoreHandle_t s_lock =NULL; //二值信号量

volatile bool s_web_stream_enable = false;
/* ============================================================
 *  HTML 查看页面（手机浏览器打开 http://<ESP32-IP>/ 即可）
 * ============================================================ */
static const char *HTML_PAGE =
"<!DOCTYPE html>"
"<html><head><meta charset='utf-8'>"
"<meta name='viewport' content='width=device-width,initial-scale=1,maximum-scale=1,user-scalable=no'>"
"<title>ESP32-S3 Camera</title>"
"<style>"
"body{margin:0;background:#111;color:#eee;text-align:center;font-family:monospace;padding-top:12px;}"
"#status{color:#ff0;margin:0 0 6px 0;font-size:15px;}"
"#detinfo{color:#0ff;margin:0 0 8px 0;font-size:14px;min-height:18px;}"
".wrap{position:relative;width:96vw;max-width:640px;margin:0 auto;}"
"#cam{display:block;width:100%;background:#000;border:1px solid #333;}"
"#overlay{position:absolute;left:0;top:0;width:100%;height:100%;pointer-events:none;}"
"button{font-size:16px;padding:9px 16px;margin:8px 4px;border:0;border-radius:8px;cursor:pointer;}"
"#start{background:#28a745;color:#fff;}#stop{background:#dc3545;color:#fff;}"
"#ai{background:#007bff;color:#fff;}#snap{background:#ff9800;color:#fff;}"
"</style></head><body>"
"<div id='status'>Connecting...</div>"
"<div id='detinfo'>AI: Person 0 | Face 0</div>"
"<div class='wrap'><img id='cam' alt='camera stream'><canvas id='overlay'></canvas></div>"
"<div><button id='start'>START</button><button id='stop'>STOP</button>"
"<button id='ai'>AI: ON</button><button id='snap'>SNAP</button></div>"
"<script>"
"var ws=null,retry=null,curUrl=null,pendingBlob=null,lastBlob=null,decoding=false,aiOn=true,frames=0,lastTs=performance.now(),lastRx=0;"
"var statusText=document.getElementById('status');"
"var detInfo=document.getElementById('detinfo');"
"var img=document.getElementById('cam');"
"var cvs=document.getElementById('overlay'),ctx=cvs.getContext('2d');"
"function setStatus(t,c){statusText.textContent=t;statusText.style.color=c;}"
"function drawDet(d){"
" var cw=img.clientWidth||320,ch=img.clientHeight||240;"
" if(cvs.width!==cw||cvs.height!==ch){cvs.width=cw;cvs.height=ch;}"
" ctx.clearRect(0,0,cw,ch);"
" var sx=cw/(d.w||320),sy=ch/(d.h||240);"
" ctx.lineWidth=2;ctx.font='bold 13px monospace';"
" (d.persons||[]).forEach(function(b){"
"  var x=b[0]*sx,y=b[1]*sy,w=(b[2]-b[0])*sx,h=(b[3]-b[1])*sy;"
"  ctx.strokeStyle='#ff0';ctx.strokeRect(x,y,w,h);"
"  ctx.fillStyle='#ff0';ctx.fillText('Person '+b[4]+'%',x+2,y>14?y-4:y+14);"
" });"
" (d.faces||[]).forEach(function(b){"
"  var x=b[0]*sx,y=b[1]*sy,w=(b[2]-b[0])*sx,h=(b[3]-b[1])*sy;"
"  ctx.strokeStyle='#f33';ctx.strokeRect(x,y,w,h);"
"  ctx.fillStyle='#f33';ctx.fillText('Face '+b[4]+'%',x+2,y>14?y-4:y+14);"
" });"
" var pc=(d.persons||[]).length,fc=(d.faces||[]).length;"
" detInfo.textContent='AI: Person '+pc+' | Face '+fc;"
" detInfo.style.color=(pc>0||fc>0)?'#ff4444':'#0ff';"
"}"
"function renderBlob(blob){"
" decoding=true;"
" var url=URL.createObjectURL(blob);"
" var prev=curUrl;"
" curUrl=url;"
" function done(){"
"  if(prev){URL.revokeObjectURL(prev);prev=null;}"
"  decoding=false;"
"  if(pendingBlob){var next=pendingBlob;pendingBlob=null;renderBlob(next);}"
" }"
" img.onload=done;"
" img.onerror=done;"
" img.src=url;"
"}"
"function connect(){"
" if(ws && (ws.readyState===0 || ws.readyState===1)) return;"
" var proto=(location.protocol==='https:')?'wss://':'ws://';"
" ws=new WebSocket(proto+location.host+'/ws');"
" ws.binaryType='blob';"
" ws.onopen=function(){frames=0;lastTs=performance.now();lastRx=Date.now();setStatus('Connected - waiting for frames','#0f0');ws.send('START');};"
" ws.onmessage=function(ev){"
"  if(typeof ev.data==='string'){try{var d=JSON.parse(ev.data);if(d.type==='det')drawDet(d);}catch(e){}return;}"
"  if(!(ev.data instanceof Blob)) return;"
"  lastRx=Date.now();lastBlob=ev.data;"
"  if(decoding){pendingBlob=ev.data;}else{renderBlob(ev.data);}"
"  frames++;"
"  var now=performance.now();"
"  if(now-lastTs>=1000){"
"   var fps=(frames*1000/(now-lastTs)).toFixed(1);"
"   setStatus('Streaming: '+fps+' FPS','#0f0');"
"   frames=0;lastTs=now;"
"  }"
" };"
" ws.onclose=function(){setStatus('Disconnected - reconnecting...','#f00');if(retry)clearTimeout(retry);retry=setTimeout(connect,2000);};"
" ws.onerror=function(){setStatus('WebSocket error','#f00');};"
"}"
"setInterval(function(){if(ws && ws.readyState===1 && lastRx && Date.now()-lastRx>4000){setStatus('Stream stalled - reconnecting...','#ff0');ws.close();}},2000);"
"function send(cmd){if(ws && ws.readyState===1)ws.send(cmd);}"
"document.getElementById('start').onclick=function(){send('START');};"
"document.getElementById('stop').onclick=function(){send('STOP');};"
"document.getElementById('ai').onclick=function(){aiOn=!aiOn;this.textContent=aiOn?'AI: ON':'AI: OFF';this.style.background=aiOn?'#007bff':'#666';send(aiOn?'AI_ON':'AI_OFF');};"
"document.getElementById('snap').onclick=function(){if(!lastBlob)return;var a=document.createElement('a');a.href=URL.createObjectURL(lastBlob);a.download='cam_'+Date.now()+'.jpg';a.click();setTimeout(function(){URL.revokeObjectURL(a.href);},1000);};"
"connect();"
"</script></body></html>";
/*---------------------内存优化 分配内存到PSRAM里面去 --------------*/

static void * ws_malloc(size_t n)
{
    void *p=heap_caps_malloc(n,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(p ==NULL)
    {
        p =malloc(n);
    }
    return p;
}


/* ============================================================
 *  WebSocket 客户端管理
 * ============================================================ */

static void ws_client_add(int fd)
{
    xSemaphoreTake(s_lock,portMAX_DELAY);/*上一层互斥锁防止这块数据内存被两个任务同时访问*/
    /* 如果同一个 fd 已存在，直接重置状态避免重复占槽 */
    for(size_t i=0; i<WS_MAX_CLIENTS;i++)
    {
        if(s_clients[i].active && s_clients[i].fd == fd)
        {
            s_clients[i].busy = false;
            s_web_stream_enable = true;
            xSemaphoreGive(s_lock);
            return;
        }
    }
    for(size_t i=0; i<WS_MAX_CLIENTS;i++)
    {
        if(!s_clients[i].active)
        {
            s_clients[i].fd     = fd;
            s_clients[i].busy   = false;
            s_clients[i].active = true;
            s_client_count++;
            s_web_stream_enable = true;
            xSemaphoreGive(s_lock);
            return;
        }
    }
    xSemaphoreGive(s_lock);
    ESP_LOGW(TAG, "too many clients...");
}

/* 移除一个客户端（断开时调用） */
static void ws_client_remove(int fd)
{
    xSemaphoreTake(s_lock,portMAX_DELAY);
    for (size_t i = 0; i < WS_MAX_CLIENTS; i++) {
        if (s_clients[i].active && s_clients[i].fd == fd) {
            s_clients[i].active = false;
            s_clients[i].busy   = false;
            if (s_client_count > 0) s_client_count--;
            if (s_client_count == 0) s_web_stream_enable = false;
            ESP_LOGI(TAG, "client disconnected: fd=%d (total=%u)",
                     fd, (unsigned)s_client_count);
            xSemaphoreGive(s_lock);
            return;
        }
    }
    xSemaphoreGive(s_lock);
}

static void ws_client_clear_busy(int fd)
{
    xSemaphoreTake(s_lock,portMAX_DELAY);
    for(size_t i =0;i<WS_MAX_CLIENTS; i++)
    {
        if(s_clients[i].active && s_clients[i].fd ==fd)
        {
            s_clients[i].busy =false;
            break;
        }
    }
    xSemaphoreGive(s_lock);
}
/* ============================================================
 *  异步发送作业（由 HTTP 服务器任务执行，线程安全）
 * ============================================================ */

typedef struct {
    httpd_handle_t server;
    int            fd;
    uint8_t       *payload;   // 指向拷贝的 JPEG 数据
    size_t         len;
} ws_send_job_t;

static void ws_send_job_fn(void *arg)/*函数会在httpd任务中执行*/
{
    ws_send_job_t *job =(ws_send_job_t *)arg;

    httpd_ws_frame_t frame =/*这里是应用层封装告诉底层，我将要发二进制,而且是一帧完整的帧final*/
    {
        .type =HTTPD_WS_TYPE_BINARY,
        .payload =job->payload,
        .len =job->len,
        .final =true,
    };

    esp_err_t err = httpd_ws_send_frame_async(job->server,job->fd,&frame);
    if(err !=ESP_OK)
    {
        ESP_LOGE(TAG,"send failed fd=%d :%s",job->fd,esp_err_to_name(err));
        ws_client_remove(job->fd);
        httpd_sess_trigger_close(job->server, job->fd);
    }
    else
    {
        ws_client_clear_busy(job->fd);
    }

    free(job->payload);/*发送完了，释放图像内存*/
    free(job);
}

static esp_err_t root_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req,"text/html; charset=utf-8");
    httpd_resp_send(req,HTML_PAGE,HTTPD_RESP_USE_STRLEN);/*发送esp32里面的这个网页运行程序*/
    ESP_LOGI(TAG,"发送网页代码");
    return ESP_OK;
}

static esp_err_t ws_handler(httpd_req_t *req)
{
    /*阶段1 握手*/
    if(req->method ==HTTP_GET)
    {
        int fd = httpd_req_to_sockfd(req);
        int nodelay = 1;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay));
        ws_client_add(fd);
        ESP_LOGI(TAG,"Handshake done ,client fd =%d added",fd);
        return ESP_OK;
    }
    /*阶段2 握手成功后，假如手机发来了控制指令*/
    httpd_ws_frame_t frame;
    memset(&frame, 0, sizeof(httpd_ws_frame_t));
    esp_err_t err = httpd_ws_recv_frame(req, &frame, 0);
    if(err != ESP_OK)
    {
        ESP_LOGW(TAG, "ws recv header failed: %s", esp_err_to_name(err));
        return err;
    }
    if(frame.type == HTTPD_WS_TYPE_CLOSE)
    {
        ws_client_remove(httpd_req_to_sockfd(req));
        return ESP_OK;
    }
    if(frame.len > 0)
    {
        uint8_t *buf = malloc(frame.len + 1);
        if(buf == NULL)
        {
            ESP_LOGE(TAG, "ws cmd malloc failed");
            return ESP_ERR_NO_MEM;
        }
        frame.payload = buf;

        err = httpd_ws_recv_frame(req, &frame, frame.len);
        if(err != ESP_OK)
        {
            free(buf);
            return err;
        }
        buf[frame.len] = '\0';

        if(strcmp((char *)buf, "START") == 0)
        {
            s_web_stream_enable = true;
            ESP_LOGI(TAG,"启动推流");
        }else if(strcmp((char *)buf,"STOP") == 0)
        {
            s_web_stream_enable = false;
            ESP_LOGI(TAG,"关闭数据推流");
        }else if(strcmp((char *)buf,"AI_ON") == 0)
        {
            ai_detect_set_enable(true);
        }else if(strcmp((char *)buf,"AI_OFF") == 0)
        {
            ai_detect_set_enable(false);
        }
        else
        {
            ESP_LOGW(TAG,"收到了错误指令：%s",buf);
        }

        free(buf);
    }
    return ESP_OK;
}


/*--------------------- 路由组测表--------------------*/
static const httpd_uri_t uri_root =
{
    .uri = "/",                 //对应路径 http：// ip /
    .method =HTTP_GET,          //只是接受GET请求
    .handler =root_handler,     //遇到这个请求，去执行root——handler
};

static const httpd_uri_t uri_ws =
{
    .uri = "/ws",               //对应路径 ws ://ip/ws
    .method = HTTP_GET,         //握手阶段依然是get
    .handler =ws_handler,       //遇到这个请求，去执行ws_handler
    .is_websocket =true,        //底层这个不是普通的请求
};
/*-------------当某个socket断开时候触发-------------------*/
static void ws_close_handler(httpd_handle_t hd,int fd)
{
    (void)hd;
    ESP_LOGW(TAG,"Socket %d closed ,removing client.....",fd);
    ws_client_remove(fd);
    close(fd);
}
/*--------------启动的时候会触发这个----------------------*/

esp_err_t camera_websocket_start(void)
{
    s_lock =xSemaphoreCreateMutex();/*创建互斥锁*/

    httpd_config_t config =HTTPD_DEFAULT_CONFIG();
    config.server_port  =   80;
    config.stack_size   =   8192;
    config.task_priority =  4;          /* 低于 WiFi/lwIP 任务，避免阻塞协议栈 */
    config.max_open_sockets = 5;
    config.send_wait_timeout = 2;       /* 发送超时缩短为 2s，避免 httpd 长期卡死 */
    config.recv_wait_timeout = 2;
    config.close_fn     = ws_close_handler;/*断开连接时的回调*/
    config.lru_purge_enable =true;
    /*创建底层socket 并开始accept连接*/
    esp_err_t err = httpd_start(&s_server,&config);
    if (err != ESP_OK) {
    ESP_LOGE(TAG, "httpd_start failed: %s", esp_err_to_name(err));
    return err;
            }       
    /*注册路由 / 用普通 HTTP ，/ws websocket */
    httpd_register_uri_handler(s_server, &uri_root);
    httpd_register_uri_handler(s_server,&uri_ws);
    ESP_LOGI(TAG, "web server started on port 80");
    return ESP_OK;
}


void camera_websocket_push_frame(camera_fb_t *fb)
{
    if(fb ==NULL || s_server ==NULL)
    {
        if(fb)esp_camera_fb_return(fb);
        return;
    }

    /* 先检查是否有空闲的在线客户端，没有则直接丢帧，避免白白做 CPU 软件 JPEG 编码 */
    int fds[WS_MAX_CLIENTS];
    int n = 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    for(size_t i = 0; i < WS_MAX_CLIENTS; i++)
    {
        if(s_clients[i].active && !s_clients[i].busy)
        {
            s_clients[i].busy = true;
            fds[n++] = s_clients[i].fd;
        }
    }
    xSemaphoreGive(s_lock);

    if(n == 0)
    {
        esp_camera_fb_return(fb);
        return;
    }

    const uint8_t *jpeg = NULL;
    size_t         jlen = 0;
    uint8_t       *converted = NULL;

    if(fb->format == PIXFORMAT_JPEG)
    {
        jpeg = fb->buf;
        jlen = fb->len;
    }else
    {
        if(!frame2jpg(fb, WS_JPEG_QUALITY, &converted, &jlen))
        {
            ESP_LOGE(TAG, "frame2jpg failed");
            for(int i = 0; i < n; i++) ws_client_clear_busy(fds[i]);
            esp_camera_fb_return(fb);
            return;
        }
        jpeg = converted;
    }

    for(int i = 0; i < n; i++)
    {
        uint8_t *payload = NULL;
        /* 单客户端且使用 frame2jpg 输出时直接移交所有权，省去一次 malloc + memcpy */
        if(n == 1 && converted != NULL)
        {
            payload = converted;
            converted = NULL;
        }
        else
        {
            payload = ws_malloc(jlen);
            if(payload == NULL){ws_client_clear_busy(fds[i]);continue;}
            memcpy(payload, jpeg, jlen);
        }

        ws_send_job_t *job = malloc(sizeof(ws_send_job_t));
        if(job == NULL){free(payload);ws_client_clear_busy(fds[i]);continue;}
        job->server  = s_server;
        job->fd      = fds[i];
        job->payload = payload;
        job->len     = jlen;

        if(httpd_queue_work(s_server, ws_send_job_fn, job) != ESP_OK)
        {
            free(payload);free(job);ws_client_clear_busy(fds[i]);
        }
    }
    free(converted);
    esp_camera_fb_return(fb);
}

static void ws_text_job_fn(void *arg)
{
    ws_send_job_t *job = (ws_send_job_t *)arg;
    httpd_ws_frame_t frame = {
        .type    = HTTPD_WS_TYPE_TEXT,
        .payload = job->payload,
        .len     = job->len,
        .final   = true,
    };
    esp_err_t err = httpd_ws_send_frame_async(job->server, job->fd, &frame);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "send text failed fd=%d: %s", job->fd, esp_err_to_name(err));
    }
    free(job->payload);
    free(job);
}

void camera_websocket_push_detect_json(const char *json)
{
    if (json == NULL || s_server == NULL) return;
    size_t len = strlen(json);
    if (len == 0) return;

    int fds[WS_MAX_CLIENTS];
    int n = 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (size_t i = 0; i < WS_MAX_CLIENTS; i++) {
        if (s_clients[i].active) {
            fds[n++] = s_clients[i].fd;
        }
    }
    xSemaphoreGive(s_lock);

    for (int i = 0; i < n; i++) {
        uint8_t *copy = malloc(len);
        if (copy == NULL) continue;
        memcpy(copy, json, len);

        ws_send_job_t *job = malloc(sizeof(ws_send_job_t));
        if (job == NULL) { free(copy); continue; }
        job->server  = s_server;
        job->fd      = fds[i];
        job->payload = copy;
        job->len     = len;

        if (httpd_queue_work(s_server, ws_text_job_fn, job) != ESP_OK) {
            free(copy);
            free(job);
        }
    }
}





