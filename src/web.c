#include "web.h"
#include "config.h"
#include "storage.h"
#include <stdio.h>
#include <string.h>
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

/* Everything on the page except log.csv is served from RAM so it works without the SD card */
#define EVENT_MAX   20
#define HIST_MAX    1440            /* 10 days at one sample per 10 min */
#define HIST_SEND   240             /* points sent to the browser */

typedef struct { uint32_t t_s; char name[16]; } event_t;
typedef struct { uint32_t t_s; int16_t temp_x100; uint16_t ah_x100; } hist_t;

static web_status_t s_snap;
static char s_state[24] = "BOOT";
static char s_reason[16] = "?";
static uint32_t s_resets;
static event_t s_ev[EVENT_MAX];
static int s_ev_n, s_ev_head;
static hist_t s_hist[HIST_MAX];
static int s_hist_n, s_hist_head;
static SemaphoreHandle_t s_lock;

static uint32_t uptime_s(void) { return (uint32_t)(esp_timer_get_time() / 1000000); }

void web_set_boot_info(const char *reason, uint32_t count)
{
    strlcpy(s_reason, reason, sizeof s_reason);
    s_resets = count;
}

void web_update(const web_status_t *s)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_snap = *s;
    strlcpy(s_state, s->state, sizeof s_state);
    s_snap.state = s_state;
    xSemaphoreGive(s_lock);
}

void web_event(const char *state)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    event_t *e = &s_ev[s_ev_head];
    e->t_s = uptime_s();
    strlcpy(e->name, state, sizeof e->name);
    s_ev_head = (s_ev_head + 1) % EVENT_MAX;
    if (s_ev_n < EVENT_MAX) s_ev_n++;
    xSemaphoreGive(s_lock);
}

void web_history_add(const reading_t *r)
{
    if (!r->valid) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    hist_t *h = &s_hist[s_hist_head];
    h->t_s = uptime_s();
    h->temp_x100 = (int16_t)(r->temp_c * 100.0f);
    h->ah_x100 = (uint16_t)(r->ah_gm3 * 100.0f);
    s_hist_head = (s_hist_head + 1) % HIST_MAX;
    if (s_hist_n < HIST_MAX) s_hist_n++;
    xSemaphoreGive(s_lock);
}

static const char PAGE[] =
"<!DOCTYPE html><html><head><meta charset='utf-8'>"
"<meta name='viewport' content='width=device-width,initial-scale=1'>"
"<title>TSI SmartVent V3</title><style>"
"body{font-family:sans-serif;margin:8px;max-width:760px}"
"h1{font-size:20px}h2{font-size:15px;margin:14px 0 4px;border-bottom:1px solid #ccc}"
"table{border-collapse:collapse}td,th{padding:2px 10px 2px 0;text-align:left;font-size:14px}"
".ok{color:#070}.bad{color:#b00;font-weight:bold}.big{font-size:18px}"
"canvas{width:100%;height:200px;border:1px solid #ccc}</style></head><body>"
"<h1>TSI SmartVent V3</h1><div id='age' style='font-size:12px'>loading...</div>"
"<h2>Status</h2><table id='st'></table>"
"<h2>Readings</h2><table id='rd'></table>"
"<h2>Health</h2><table id='hl'></table>"
"<h2>10-day history (since reset)</h2>"
"<canvas id='c' width='740' height='200'></canvas>"
"<div style='font-size:12px'><span style='color:#06c'>&#9632;</span> Absolute humidity g/m3 "
"<span style='color:#c60'>&#9632;</span> Temperature C</div>"
"<h2>State changes</h2><table id='ev'></table>"
"<p><a href='/log.csv'>Download log.csv</a></p>"
"<script>"
"function T(s){if(s==null||s<0)return'-';var d=Math.floor(s/86400),h=Math.floor(s%86400/3600),m=Math.floor(s%3600/60);"
"return(d?d+'d ':'')+(h||d?h+'h ':'')+m+'m '+(s%60)+'s'}"
"function R(r){if(r==null)return'<span class=bad>no reading yet</span>';"
"if(r.fail)return'<span class=bad>READ FAILED (T=0, RH=0)</span>';"
"return r.t.toFixed(1)+' C, '+r.rh.toFixed(0)+' %RH, '+r.ah.toFixed(2)+' g/m3, '+r.vp.toFixed(2)+' hPa vapor'}"
"function Row(a,b){return'<tr><th>'+a+'</th><td>'+b+'</td></tr>'}"
"function F(o){return o?'<span class=ok>ON</span>':'OFF'}"
"function U(){fetch('/data').then(r=>r.json()).then(d=>{"
"document.getElementById('age').innerHTML='Updated '+new Date().toLocaleTimeString();"
"var s=Row('State','<span class=big>'+d.state+'</span>')+Row('Time left in state',T(d.remaining))"
"+Row('Fan 1',F(d.fan1))+Row('Fan 2 + external',F(d.fan2))+Row('LEDs',d.led)"
"+Row('Unfavorable count',d.unfav+' of '+d.unfav_max)+Row('Uptime',T(d.uptime))"
"+Row('Last reset',d.reason+' (boot #'+d.resets+')');"
"document.getElementById('st').innerHTML=s;"
"var dl=(d.in&&d.out&&d.in.ah!=null&&d.out.ah!=null)?(d.in.ah-d.out.ah).toFixed(2)+' g/m3 (fans run at >= 2.5)':'-';"
"document.getElementById('rd').innerHTML=Row('Inside',R(d.in))+Row('Outside',R(d.out))+Row('Inside - outside AH',dl)"
"+Row('Live sensor',R(d.live)+(d.live_age>=0?' ('+d.live_age+' s ago)':''))"
"+Row('Failed reads','<span class='+(d.fails?'bad':'ok')+'>'+d.fails+'</span>'+(d.last_fail?' (last at uptime '+T(d.last_fail)+')':''));"
"document.getElementById('hl').innerHTML=Row('SD card',d.sd?'<span class=ok>mounted</span>':'<span class=bad>not mounted</span>')"
"+Row('Last log write',d.sd?(d.sd_write?'<span class=ok>OK</span>':'<span class=bad>FAILED</span>'):'-')"
"+Row('log.csv size',d.log_bytes+' bytes')+Row('Free heap',d.heap+' bytes (min '+d.heap_min+')');"
"var e='';d.events.forEach(function(x){e+='<tr><td>'+T(x[0])+'</td><td>'+x[1]+'</td></tr>'});"
"document.getElementById('ev').innerHTML=e||'<tr><td>none</td></tr>'"
"}).catch(function(){document.getElementById('age').innerHTML='<span class=bad>connection lost</span>'})}"
"function H(){fetch('/history').then(r=>r.json()).then(function(p){"
"var c=document.getElementById('c'),g=c.getContext('2d');g.clearRect(0,0,c.width,c.height);if(p.length<2)return;"
"var t0=p[0][0],t1=p[p.length-1][0]||1;"
"function line(i,col){var mn=1e9,mx=-1e9;p.forEach(function(q){mn=Math.min(mn,q[i]);mx=Math.max(mx,q[i])});"
"if(mx==mn)mx=mn+1;g.strokeStyle=col;g.beginPath();p.forEach(function(q,k){"
"var x=(q[0]-t0)/Math.max(1,t1-t0)*(c.width-10)+5,y=c.height-5-(q[i]-mn)/(mx-mn)*(c.height-10);"
"k?g.lineTo(x,y):g.moveTo(x,y)});g.stroke();g.fillStyle=col;g.fillText(mn.toFixed(1)+'..'+mx.toFixed(1),5,i==2?12:24)}"
"line(2,'#06c');line(1,'#c60')})}"
"U();H();setInterval(U,10000);setInterval(H,60000);"
"</script></body></html>";

static esp_err_t root_get(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_send(req, PAGE, sizeof PAGE - 1);
}

static int jr(char *b, size_t n, const reading_t *r)
{
    if (!r->taken) return snprintf(b, n, "null");
    if (!r->valid) return snprintf(b, n, "{\"fail\":1}");
    return snprintf(b, n, "{\"t\":%.2f,\"rh\":%.1f,\"ah\":%.2f,\"vp\":%.2f}", r->temp_c, r->rh_pct, r->ah_gm3, r->vp_hpa);
}

static esp_err_t data_get(httpd_req_t *req)
{
    web_status_t s;
    event_t ev[EVENT_MAX];
    int evn, evh;
    char state[24];
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s = s_snap;
    strlcpy(state, s_state, sizeof state);
    memcpy(ev, s_ev, sizeof ev);
    evn = s_ev_n; evh = s_ev_head;
    xSemaphoreGive(s_lock);

    char b[1792];
    int n = snprintf(b, sizeof b, "{\"state\":\"%s\",\"remaining\":%ld,\"fan1\":%d,\"fan2\":%d,\"uptime\":%lu,"
                     "\"led\":\"%s\",\"unfav\":%lu,\"unfav_max\":%lu,"
                     "\"reason\":\"%s\",\"resets\":%lu,\"in\":",
                     state, (long)s.remaining_s, s.fan1, s.fan2, (unsigned long)uptime_s(),
                     s.led ? s.led : "-", (unsigned long)s.unfav, (unsigned long)s.unfav_max,
                     s_reason, (unsigned long)s_resets);
    n += jr(b + n, sizeof b - n, &s.in);
    n += snprintf(b + n, sizeof b - n, ",\"out\":");
    n += jr(b + n, sizeof b - n, &s.out);
    n += snprintf(b + n, sizeof b - n, ",\"live\":");
    n += jr(b + n, sizeof b - n, &s.live);
    n += snprintf(b + n, sizeof b - n,
                  ",\"live_age\":%ld,\"fails\":%lu,\"last_fail\":%lu,\"sd\":%d,\"sd_write\":%d,"
                  "\"log_bytes\":%lu,\"heap\":%lu,\"heap_min\":%lu,\"events\":[",
                  s.live.taken ? (long)s.live_age_s : -1L, (unsigned long)s.fail_count,
                  (unsigned long)s.last_fail_s, storage_ok(), storage_last_write_ok(),
                  (unsigned long)storage_log_size(), (unsigned long)esp_get_free_heap_size(),
                  (unsigned long)esp_get_minimum_free_heap_size());
    /* newest first */
    for (int i = 0; i < evn && n < (int)sizeof b - 48; i++) {
        const event_t *e = &ev[(evh - 1 - i + EVENT_MAX) % EVENT_MAX];
        n += snprintf(b + n, sizeof b - n, "%s[%lu,\"%s\"]", i ? "," : "", (unsigned long)e->t_s, e->name);
    }
    n += snprintf(b + n, sizeof b - n, "]}");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, b, n);
}

static esp_err_t history_get(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/json");
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int total = s_hist_n;
    xSemaphoreGive(s_lock);
    int step = total > HIST_SEND ? total / HIST_SEND : 1;

    httpd_resp_send_chunk(req, "[", 1);
    bool first = true;
    for (int i = 0; i < total; i += step) {
        hist_t h;
        xSemaphoreTake(s_lock, portMAX_DELAY);
        int idx = (s_hist_head - s_hist_n + i + HIST_MAX) % HIST_MAX;
        h = s_hist[idx];
        xSemaphoreGive(s_lock);
        char b[48];
        int n = snprintf(b, sizeof b, "%s[%lu,%.2f,%.2f]", first ? "" : ",",
                         (unsigned long)h.t_s, h.temp_x100 / 100.0, h.ah_x100 / 100.0);
        first = false;
        if (httpd_resp_send_chunk(req, b, n) != ESP_OK) return ESP_FAIL;
    }
    httpd_resp_send_chunk(req, "]", 1);
    return httpd_resp_send_chunk(req, NULL, 0);
}

static esp_err_t log_get(httpd_req_t *req)
{
    if (!storage_ok()) return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "SD card not mounted");
    if (!storage_lock(2000)) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "busy");
    FILE *f = fopen(SD_MOUNT_POINT "/log.csv", "r");
    if (!f) {
        storage_unlock();
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "no log yet");
    }
    httpd_resp_set_type(req, "text/csv");
    httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=log.csv");
    char buf[1024];
    size_t n;
    esp_err_t e = ESP_OK;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
        if ((e = httpd_resp_send_chunk(req, buf, n)) != ESP_OK) break;
    }
    fclose(f);
    storage_unlock();
    if (e == ESP_OK) httpd_resp_send_chunk(req, NULL, 0);
    return e;
}

void web_start(void)
{
    s_lock = xSemaphoreCreateMutex();

    esp_netif_init();
    esp_event_loop_create_default();
    esp_netif_create_default_wifi_ap();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    esp_wifi_init(&cfg);
    wifi_config_t ap = { .ap = {
        .ssid = AP_SSID, .ssid_len = sizeof(AP_SSID) - 1,
        .password = AP_PASSWORD, .max_connection = 4,
        .authmode = WIFI_AUTH_WPA2_PSK,
    } };
    esp_wifi_set_mode(WIFI_MODE_AP);
    esp_wifi_set_config(WIFI_IF_AP, &ap);
    esp_wifi_start();

    httpd_handle_t h = NULL;
    httpd_config_t hc = HTTPD_DEFAULT_CONFIG();
    hc.stack_size = 6144;
    if (httpd_start(&h, &hc) == ESP_OK) {
        const httpd_uri_t uris[] = {
            { .uri = "/",         .method = HTTP_GET, .handler = root_get },
            { .uri = "/data",     .method = HTTP_GET, .handler = data_get },
            { .uri = "/history",  .method = HTTP_GET, .handler = history_get },
            { .uri = "/log.csv",  .method = HTTP_GET, .handler = log_get },
        };
        for (size_t i = 0; i < sizeof uris / sizeof uris[0]; i++) httpd_register_uri_handler(h, &uris[i]);
    }
}
