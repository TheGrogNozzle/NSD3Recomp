// curl stand-ins for the Windows and Android builds, where curl itself is left out
// (cmake/DecompSources.cmake): its Switch configuration does not build against Windows'
// or bionic's network headers, and the port plays offline anyway.
//
// The only caller is DemonWare's HTTP layer (bdHTTPCurl.cpp). Every transfer here ends
// at once with no result, which it reports as a failed request, as a console with no
// network would. Other platforms build the real curl and leave this file empty.
#if defined(_WIN32) || defined(__ANDROID__)
#include <stddef.h>

enum { D3_CURLE_OK = 0, D3_CURLE_FAILED_INIT = 2 };
enum { D3_CURLM_OK = 0 };

static char g_handle;   // a non-null handle; nothing is ever stored in it

int curl_global_init_mem(long flags, void * m, void * f, void * r, void * s, void * c)
{
    (void)flags; (void)m; (void)f; (void)r; (void)s; (void)c;
    return D3_CURLE_OK;
}
void curl_global_cleanup(void) {}
void * curl_version_info(int which) { (void)which; return NULL; }

void * curl_easy_init(void) { return &g_handle; }
void curl_easy_cleanup(void * curl) { (void)curl; }
int curl_easy_setopt(void * curl, int option, ...) { (void)curl; (void)option; return D3_CURLE_OK; }
int curl_easy_getinfo(void * curl, int info, ...) { (void)curl; (void)info; return D3_CURLE_FAILED_INIT; }
const char * curl_easy_strerror(int code) { (void)code; return "no network (offline build)"; }

void * curl_multi_init(void) { return &g_handle; }
int curl_multi_cleanup(void * multi) { (void)multi; return D3_CURLM_OK; }
int curl_multi_add_handle(void * multi, void * curl) { (void)multi; (void)curl; return D3_CURLM_OK; }
int curl_multi_remove_handle(void * multi, void * curl) { (void)multi; (void)curl; return D3_CURLM_OK; }
int curl_multi_perform(void * multi, int * running)
{
    (void)multi;
    *running = 0;   // finished at once...
    return D3_CURLM_OK;
}
void * curl_multi_info_read(void * multi, int * queued)
{
    (void)multi;
    *queued = 0;    // ...with no result, so the request counts as failed
    return NULL;
}

void * curl_slist_append(void * list, const char * text) { (void)text; return list; }
void curl_slist_free_all(void * list) { (void)list; }
#endif
