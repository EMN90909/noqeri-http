/* SPDX-License-Identifier: Apache-2.0 */
#include <curl/curl.h>
#include <stdint.h>
#include <stddef.h>
#include <limits.h>
#include <string.h>
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <pthread.h>
#endif

static CURLcode init_result=CURLE_FAILED_INIT;
#if defined(_WIN32)
static INIT_ONCE init_once=INIT_ONCE_STATIC_INIT;
static BOOL CALLBACK init_curl(PINIT_ONCE once,PVOID param,PVOID *context){
    (void)once;(void)param;(void)context;
    init_result=curl_global_init(CURL_GLOBAL_DEFAULT);return TRUE;
}
static void ensure_init(void){InitOnceExecuteOnce(&init_once,init_curl,NULL,NULL);}
#else
static pthread_once_t init_once=PTHREAD_ONCE_INIT;
static void init_curl(void){init_result=curl_global_init(CURL_GLOBAL_DEFAULT);}
static void ensure_init(void){pthread_once(&init_once,init_curl);}
#endif
struct response{unsigned char *data;size_t cap,n;int overflow;};
static size_t body_cb(char *p,size_t width,size_t count,void *context){
    struct response *r=context;
    if(width&&count>SIZE_MAX/width){r->overflow=1;return 0;}
    size_t n=width*count;
    if(n>r->cap-r->n){r->overflow=1;return 0;}
    if(n)memcpy(r->data+r->n,p,n);
    r->n+=n;return n;
}
uint64_t nq_http_session(void){
    ensure_init();
    if(init_result!=CURLE_OK)return 0;
    return (uint64_t)(uintptr_t)curl_easy_init();
}
void nq_http_close(uint64_t h){if(h)curl_easy_cleanup((CURL*)(uintptr_t)h);}
/* One complete HTTP request. A session retains the curl connection cache.
 * Only HTTP(S), no automatic redirects, verified TLS, direct connection.
 * -1 invalid, -2 timeout, -3 provider, -4 body too large. HTTP status is separate.
 */
intptr_t nq_http_request(uint64_t h,const char *method,const char *url,void *body,size_t n,void *out,size_t cap,int32_t timeout_ms,const char *ca_file,void *status_out){
    if(!status_out)return -1;*(int64_t*)status_out=0;
    if(!h||!method||!url||(!body&&n)||(!out&&cap)||cap>INTPTR_MAX||n>INT64_MAX||timeout_ms<=0)return -1;
    if(strncmp(url,"http://",7)&&strncmp(url,"https://",8))return -1;
    if(!*method||strlen(method)>16)return -1;
    for(const char *m=method;*m;m++)if(*m<'A'||*m>'Z')return -1;
    if(!strcmp(method,"HEAD")&&n)return -1;
    CURL *c=(CURL*)(uintptr_t)h;curl_easy_reset(c);
    struct response response={out,cap,0,0};CURLcode rc;
#define SET(option,value) do{rc=curl_easy_setopt(c,option,value);if(rc!=CURLE_OK)goto fail;}while(0)
    SET(CURLOPT_URL,url);SET(CURLOPT_PROTOCOLS_STR,"http,https");SET(CURLOPT_FOLLOWLOCATION,0L);
    SET(CURLOPT_PROXY,"");SET(CURLOPT_NOSIGNAL,1L);
    SET(CURLOPT_TIMEOUT_MS,(long)timeout_ms);SET(CURLOPT_CONNECTTIMEOUT_MS,(long)timeout_ms);
    SET(CURLOPT_SSL_VERIFYPEER,1L);SET(CURLOPT_SSL_VERIFYHOST,2L);
    if(ca_file&&*ca_file)SET(CURLOPT_CAINFO,ca_file);
    SET(CURLOPT_WRITEFUNCTION,body_cb);SET(CURLOPT_WRITEDATA,&response);
    if(!strcmp(method,"HEAD")){SET(CURLOPT_NOBODY,1L);}
    else if(n||!strcmp(method,"POST")||!strcmp(method,"PUT")||!strcmp(method,"PATCH")){
        SET(CURLOPT_POSTFIELDS,n?body:"");SET(CURLOPT_POSTFIELDSIZE_LARGE,(curl_off_t)n);
    }
    SET(CURLOPT_CUSTOMREQUEST,method);
    rc=curl_easy_perform(c);if(rc!=CURLE_OK)goto fail;
    long status=0;rc=curl_easy_getinfo(c,CURLINFO_RESPONSE_CODE,&status);
    if(rc!=CURLE_OK||status<100||status>599)goto fail;
    *(int64_t*)status_out=status;return (intptr_t)response.n;
fail:
    if(response.overflow)return -4;
    return rc==CURLE_OPERATION_TIMEDOUT?-2:-3;
#undef SET
}
