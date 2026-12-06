#include "app/http.h"

#ifdef SIU_HAVE_CURL
#include <curl/curl.h>
#endif

#ifndef SIU_VERSION
#define SIU_VERSION "dev"
#endif

namespace siu {

#ifdef SIU_HAVE_CURL

namespace {

struct Transfer {
    std::string* body = nullptr;
    size_t maxBytes = 0;
    bool tooLarge = false;
    const std::atomic<bool>* cancel = nullptr;
};

size_t onData(char* data, size_t size, size_t count, void* user) {
    Transfer& transfer = *static_cast<Transfer*>(user);
    const size_t bytes = size * count;
    if (transfer.body->size() + bytes > transfer.maxBytes) {
        transfer.tooLarge = true;
        return 0;  // makes curl stop with a write error
    }
    transfer.body->append(data, bytes);
    return bytes;
}

int onProgress(void* user, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    const Transfer& transfer = *static_cast<const Transfer*>(user);
    return transfer.cancel->load() ? 1 : 0;
}

}  // namespace

bool httpAvailable() { return true; }

void httpGlobalInit() { curl_global_init(CURL_GLOBAL_DEFAULT); }
void httpGlobalCleanup() { curl_global_cleanup(); }

bool httpGet(const std::string& url, size_t maxBytes, std::string& body, std::string& error,
             const std::atomic<bool>& cancel) {
    body.clear();
    CURL* curl = curl_easy_init();
    if (!curl) {
        error = "no network";
        return false;
    }
    Transfer transfer;
    transfer.body = &body;
    transfer.maxBytes = maxBytes;
    transfer.cancel = &cancel;

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "switch-it-up/" SIU_VERSION);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 4L);
#if LIBCURL_VERSION_NUM >= 0x075500
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https,http");
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
#else
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS, static_cast<long>(CURLPROTO_HTTPS | CURLPROTO_HTTP));
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, static_cast<long>(CURLPROTO_HTTPS));
#endif
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
    // Give up on a transfer that crawls below 512 bytes a second for 20 seconds.
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 512L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 20L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, onData);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &transfer);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, onProgress);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &transfer);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);

    const CURLcode result = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_cleanup(curl);

    if (transfer.tooLarge) {
        error = "file too large";
    } else if (result == CURLE_ABORTED_BY_CALLBACK) {
        error = "cancelled";
    } else if (result == CURLE_COULDNT_RESOLVE_HOST || result == CURLE_COULDNT_CONNECT ||
               result == CURLE_OPERATION_TIMEDOUT) {
        error = "no internet connection";
    } else if (result != CURLE_OK) {
        error = curl_easy_strerror(result);
    } else if (status != 200) {
        error = status == 404 ? "not found on the server" : "server said " + std::to_string(status);
    } else {
        return true;
    }
    body.clear();
    return false;
}

#else

bool httpAvailable() { return false; }
void httpGlobalInit() {}
void httpGlobalCleanup() {}

bool httpGet(const std::string&, size_t, std::string& body, std::string& error, const std::atomic<bool>&) {
    body.clear();
    error = "this build has no network";
    return false;
}

#endif

}  // namespace siu
