#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
namespace svut::ai_transport {
struct Endpoint {std::string url,scheme,host,authority,path;unsigned port=0;bool ipv6=false;};
// Parse the exact reviewed endpoint without DNS, sockets or library loading.
Endpoint endpoint(std::string_view mode,std::string_view url);
struct Request {
    std::string mode,url,body,ca_pem,bearer;
    unsigned timeout_ms=2500,max_response_bytes=4096;
};
struct Result {
    std::string status="TRANSPORT_ERROR",error,response;
    bool network_attempted=false,request_body_sent=false;
    unsigned attempts=0,http_status=0;
    std::uint64_t body_bytes_sent=0;
};
using Cancel=std::function<bool()>;
// No code calls this before the caller has atomically consumed the exact
// explicit approval. One attempt, no redirect, proxy, retry or fallback.
Result send(const Request&,const Cancel& cancelled={});
// Compile-time scope; no runtime capability probes, DNS or sockets.
std::string https_capability();
}
