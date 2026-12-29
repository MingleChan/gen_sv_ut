#include "sim/ai_transport.hpp"
#include "core/project_ir.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <cerrno>
#include <sys/socket.h>
#include <sys/select.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <unistd.h>
#include <dlfcn.h>
#if __has_include(<curl/curl.h>)
#include <curl/curl.h>
#if LIBCURL_VERSION_NUM >= 0x075500
#define SVUT_AI_DYNAMIC_CURL 1
#endif
#endif
#endif
namespace svut::ai_transport {
namespace {
using S=std::string;using V=std::string_view;using Clock=std::chrono::steady_clock;
constexpr unsigned header_limit=32*1024,absolute_limit=4*1024*1024;
struct Fail {S status;S message;};
[[noreturn]] void fail(V status,V message){throw Fail{S(status),S(message)};}
[[noreturn]] void invalid(V message){throw std::invalid_argument("M01 endpoint: "+S(message));}
S lower(V s){S x(s);for(char& c:x)if(c>='A'&&c<='Z')c+=32;return x;}
V trim(V s){auto i=s.find_first_not_of(" \t");if(i==V::npos)return {};return s.substr(i,s.find_last_not_of(" \t")-i+1);}
unsigned number(V s,unsigned max){unsigned x=0;auto r=std::from_chars(s.data(),s.data()+s.size(),x);if(s.empty()||r.ec!=std::errc()||r.ptr!=s.data()+s.size()||x>max)invalid("bad numeric port");return x;}
bool stopped(const Cancel& c){try{return c&&c();}catch(...){return true;}}
void check_deadline(Clock::time_point end,const Cancel& cancel,const Result& r){
    if(stopped(cancel))fail(r.network_attempted?"CANCELLED_AFTER_SEND":"CANCELLED",r.network_attempted?"transfer stopped; already-sent bytes cannot be recalled":"cancelled before network attempt");
    if(Clock::now()>=end)fail("TIMEOUT","bounded transfer deadline elapsed");
}
// The peer sees the transient bearer header but must not convince the
// client to persist that credential by echoing it in the response. Check
// decoded strings and keys as well as raw bytes (JSON escapes can hide an
// exact value from a raw search). ir::parse bounds nesting to 128 levels.
// This does not purport to detect arbitrary encoded/transformed secrets.
bool repeats_bearer(const ir::Json& j,V bearer){
    if(j.is_string())return j.get_ref<const S&>().find(bearer)!=S::npos;
    if(j.is_object()){
        for(auto i=j.begin();i!=j.end();++i)
            if(i.key().find(bearer)!=S::npos||repeats_bearer(i.value(),bearer))return true;
    }else if(j.is_array())for(const auto& value:j)if(repeats_bearer(value,bearer))return true;
    return false;
}
// Restrict model output to one JSON message. Raw response stays local and
// untrusted; it cannot invoke a tool, run a command or prove a model identity.
void validate_response(const S& text,V bearer={}){
    constexpr V credential_error="response repeats transient authorization; raw reply discarded";
    try{
        if(!bearer.empty()&&text.find(bearer)!=S::npos)fail("RESPONSE_INVALID",credential_error);
        auto j=ir::parse(text,"M01 model response");
        if(!bearer.empty()&&repeats_bearer(j,bearer))fail("RESPONSE_INVALID",credential_error);
        if(!j.is_object()||!j.contains("choices")||!j.at("choices").is_array()||j.at("choices").size()!=1)fail("RESPONSE_INVALID","expected one OpenAI-compatible message choice");
        const auto& m=j.at("choices").at(0).at("message");
        if(!m.is_object()||!m.contains("content")||!m.at("content").is_string()||m.contains("tool_calls")||m.contains("function_call"))fail("RESPONSE_INVALID","expected untrusted text-only response; tools are not allowed");
    }catch(const Fail&){throw;}catch(...){fail("RESPONSE_INVALID","invalid or duplicate-key JSON response");}
}
#ifdef _WIN32
using Socket=SOCKET;constexpr Socket invalid_socket=INVALID_SOCKET;
struct Platform {Platform(){WSADATA d{};if(WSAStartup(MAKEWORD(2,2),&d))fail("TRANSPORT_UNAVAILABLE","Winsock unavailable");}~Platform(){WSACleanup();}};
int socket_error(){return WSAGetLastError();}bool again(int e){return e==WSAEWOULDBLOCK||e==WSAEINPROGRESS||e==WSAEINTR;}void close_socket(Socket s){closesocket(s);}
void nonblock(Socket s){u_long one=1;if(ioctlsocket(s,FIONBIO,&one))fail("TRANSPORT_ERROR","cannot make socket nonblocking");}
#else
using Socket=int;constexpr Socket invalid_socket=-1;struct Platform{};
int socket_error(){return errno;}bool again(int e){return e==EAGAIN||e==EWOULDBLOCK||e==EINPROGRESS||e==EINTR;}void close_socket(Socket s){close(s);}
void nonblock(Socket s){int old=fcntl(s,F_GETFL);if(old<0||fcntl(s,F_SETFL,old|O_NONBLOCK)<0||fcntl(s,F_SETFD,FD_CLOEXEC)<0)fail("TRANSPORT_ERROR","cannot make socket nonblocking");}
#endif
struct SocketGuard {Socket s=invalid_socket;~SocketGuard(){if(s!=invalid_socket)close_socket(s);}};
void wait(Socket s,bool write,Clock::time_point end,const Cancel& cancel,const Result& result){
#ifndef _WIN32
    if(s<0||s>=FD_SETSIZE)fail("TRANSPORT_ERROR","socket descriptor exceeds select budget");
#endif
    for(;;){check_deadline(end,cancel,result);fd_set reading,writing;FD_ZERO(&reading);FD_ZERO(&writing);if(write)FD_SET(s,&writing);else FD_SET(s,&reading);
        auto remain=std::chrono::duration_cast<std::chrono::microseconds>(end-Clock::now()).count();timeval t{};t.tv_usec=long(std::max<long long>(1,std::min<long long>(20000,remain)));
#ifdef _WIN32
        int rc=select(0,&reading,&writing,nullptr,&t);
#else
        int rc=select(s+1,&reading,&writing,nullptr,&t);
#endif
        if(rc>0)return;if(rc<0&&!again(socket_error()))fail("TRANSPORT_ERROR","socket readiness failed");
    }
}
void send_bytes(Socket s,V bytes,Clock::time_point end,const Cancel& cancel,Result& result,bool body){
    size_t sent=0;while(sent<bytes.size()){check_deadline(end,cancel,result);auto n=std::min<size_t>(65536,bytes.size()-sent);
#ifdef _WIN32
        int got=::send(s,bytes.data()+sent,int(n),0);
#else
        auto got=::send(s,bytes.data()+sent,n,MSG_NOSIGNAL);
#endif
        if(got>0){sent+=size_t(got);if(body)result.body_bytes_sent=sent;continue;}
        if(got<0&&again(socket_error())){wait(s,true,end,cancel,result);continue;}
        fail("TRANSPORT_ERROR","socket send failed");
    }if(body)result.request_body_sent=true;
}
struct Response {
    unsigned cap;bool header=false,chunked=false,done=false;std::uint64_t length=0,chunk=0;unsigned chunks=0;enum {ChunkSize,ChunkData,ChunkEnd} chunk_state=ChunkSize;
    S data,body;
    explicit Response(unsigned limit):cap(limit){}
    void headers(V h,Result& result){auto newline=h.find("\r\n");if(newline==V::npos)fail("RESPONSE_INVALID","missing HTTP status");auto first=h.substr(0,newline);
        if(!(first.starts_with("HTTP/1.1 ")||first.starts_with("HTTP/1.0 "))||first.size()<13||first[12]!=' ')fail("RESPONSE_INVALID","invalid HTTP status");
        auto code=first.substr(9,3);unsigned status=0;auto p=std::from_chars(code.data(),code.data()+code.size(),status);if(p.ec!=std::errc()||p.ptr!=code.data()+3||status<100||status>599)fail("RESPONSE_INVALID","bad HTTP status");result.http_status=status;
        bool has_length=false,has_transfer=false,has_type=false,has_encoding=false;h.remove_prefix(newline+2);
        while(!h.empty()){auto nl=h.find("\r\n");V row=nl==V::npos?h:h.substr(0,nl);if(row.empty())break;auto colon=row.find(':');if(colon==V::npos||colon==0)fail("RESPONSE_INVALID","malformed response header");
            auto key=lower(row.substr(0,colon));V v=trim(row.substr(colon+1));if(key.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-_")!=S::npos||v.find('\0')!=V::npos)fail("RESPONSE_INVALID","invalid header bytes");
            if(key=="content-length"){if(has_length)fail("RESPONSE_INVALID","duplicate Content-Length");has_length=true;auto n=std::from_chars(v.data(),v.data()+v.size(),length);if(v.empty()||n.ec!=std::errc()||n.ptr!=v.data()+v.size())fail("RESPONSE_INVALID","invalid Content-Length");}
            else if(key=="transfer-encoding"){if(has_transfer||lower(v)!="chunked")fail("RESPONSE_INVALID","unsupported transfer encoding");has_transfer=true;chunked=true;}
            else if(key=="content-type"){if(has_type||lower(trim(v.substr(0,v.find(';'))))!="application/json")fail("RESPONSE_INVALID","response is not JSON");has_type=true;}
            else if(key=="content-encoding"){if(has_encoding||lower(v)!="identity")fail("RESPONSE_INVALID","compressed response refused");has_encoding=true;}
            if(nl==V::npos)break;h.remove_prefix(nl+2);
        }
        if(status!=200)fail("HTTP_ERROR","model endpoint did not return HTTP 200");
        if(!has_type||has_length==has_transfer)fail("RESPONSE_INVALID","exact response framing required");if(has_length&&length>cap)fail("RESPONSE_TOO_LARGE","response body exceeds configured cap");
    }
    void feed(V next,Result& r){if(done)fail("RESPONSE_INVALID","unexpected bytes after response");
        if(data.size()>size_t(cap)+header_limit+65536||next.size()>size_t(cap)+header_limit+65536-data.size())fail("RESPONSE_TOO_LARGE","bounded HTTP framing exceeded");data.append(next);
        if(!header){auto end=data.find("\r\n\r\n");if(end==S::npos){if(data.size()>header_limit)fail("RESPONSE_TOO_LARGE","HTTP headers exceed limit");return;}
            if(end>header_limit)fail("RESPONSE_TOO_LARGE","HTTP headers exceed limit");headers(V(data).substr(0,end),r);data.erase(0,end+4);header=true;}
        if(!chunked){if(data.size()>length)fail("RESPONSE_INVALID","response exceeds declared Content-Length");if(data.size()==length){body=std::move(data);done=true;}return;}
        for(;;){
            if(chunk_state==ChunkSize){auto i=data.find("\r\n");if(i==S::npos){if(data.size()>16)fail("RESPONSE_INVALID","oversized chunk size");return;}
                if(!i||i>16||++chunks>16384)fail("RESPONSE_INVALID","invalid or excessive chunks");auto v=V(data).substr(0,i);auto q=std::from_chars(v.data(),v.data()+v.size(),chunk,16);if(q.ec!=std::errc()||q.ptr!=v.data()+v.size())fail("RESPONSE_INVALID","malformed chunk size");data.erase(0,i+2);if(chunk>cap-body.size())fail("RESPONSE_TOO_LARGE","chunked body exceeds configured cap");chunk_state=chunk?ChunkData:ChunkEnd;
            }else if(chunk_state==ChunkData){if(data.size()<chunk+2)return;if(data.compare(size_t(chunk),2,"\r\n")!=0)fail("RESPONSE_INVALID","malformed chunk framing");body.append(data,0,size_t(chunk));data.erase(0,size_t(chunk)+2);chunk_state=ChunkSize;
            }else{if(data.size()<2)return;if(data!="\r\n")fail("RESPONSE_INVALID","trailers or extra response bytes refused");done=true;return;}
        }
    }
};
void local(const Request& req,const Endpoint& endpoint,Clock::time_point end,const Cancel& cancel,Result& r){
    check_deadline(end,cancel,r);Platform platform; (void)platform;SocketGuard guard;
    auto family=endpoint.ipv6?AF_INET6:AF_INET;guard.s=socket(family,SOCK_STREAM,IPPROTO_TCP);if(guard.s==invalid_socket)fail("TRANSPORT_UNAVAILABLE","local socket unavailable");nonblock(guard.s);
    // ONLY literal loopback address construction. No getaddrinfo, DNS,
    // proxy environment, socket supplied by a model, or URL redirection.
    sockaddr_storage address{};
#ifdef _WIN32
    int length=0;
#else
    socklen_t length=0;
#endif
    if(endpoint.ipv6){auto* a=reinterpret_cast<sockaddr_in6*>(&address);a->sin6_family=AF_INET6;a->sin6_port=htons(uint16_t(endpoint.port));a->sin6_addr=in6addr_loopback;length=sizeof(*a);}
    else{auto* a=reinterpret_cast<sockaddr_in*>(&address);a->sin_family=AF_INET;a->sin_port=htons(uint16_t(endpoint.port));a->sin_addr.s_addr=htonl(INADDR_LOOPBACK);length=sizeof(*a);}
    check_deadline(end,cancel,r);r.network_attempted=true;r.attempts=1;
    if(connect(guard.s,reinterpret_cast<sockaddr*>(&address),length)!=0){if(!again(socket_error()))fail("TRANSPORT_ERROR","loopback connection refused");wait(guard.s,true,end,cancel,r);int e=0;
#ifdef _WIN32
        int n=sizeof(e);if(getsockopt(guard.s,SOL_SOCKET,SO_ERROR,reinterpret_cast<char*>(&e),&n)||e)
#else
        socklen_t n=sizeof(e);if(getsockopt(guard.s,SOL_SOCKET,SO_ERROR,&e,&n)||e)
#endif
        fail("TRANSPORT_ERROR","loopback connection not established");}
    S header="POST "+endpoint.path+" HTTP/1.1\r\nHost: "+endpoint.authority+"\r\nContent-Type: application/json\r\nAccept: application/json\r\nAccept-Encoding: identity\r\nContent-Length: "+std::to_string(req.body.size())+"\r\nConnection: close\r\n\r\n";
    send_bytes(guard.s,header,end,cancel,r,false);send_bytes(guard.s,req.body,end,cancel,r,true);
    Response response(req.max_response_bytes);std::array<char,16384> buffer{};
    while(!response.done){check_deadline(end,cancel,r);
#ifdef _WIN32
        int n=recv(guard.s,buffer.data(),int(buffer.size()),0);
#else
        auto n=recv(guard.s,buffer.data(),buffer.size(),0);
#endif
        if(n>0){response.feed(V(buffer.data(),size_t(n)),r);continue;}if(n==0)fail("RESPONSE_INVALID","connection closed before exact response completed");if(again(socket_error())){wait(guard.s,false,end,cancel,r);continue;}fail("TRANSPORT_ERROR","socket receive failed");}
    validate_response(response.body);r.response=std::move(response.body);r.status="RECEIVED";
}
#ifdef SVUT_AI_DYNAMIC_CURL
// Optional modern libcurl on a trusted system path, never linked into an
// offline binary. Old EL7 curl 7.29 and missing/unsupported runtime are
// visibly unavailable; never fall back to HTTP or an external program.
struct Curl {
    void* lib=nullptr;decltype(&curl_global_init) init=nullptr;decltype(&curl_global_cleanup) cleanup=nullptr;
    decltype(&curl_version_info) info=nullptr;decltype(&curl_easy_init) easy_init=nullptr;decltype(&curl_easy_cleanup) easy_cleanup=nullptr;
    decltype(&curl_easy_setopt) set=nullptr;decltype(&curl_easy_perform) perform=nullptr;decltype(&curl_easy_getinfo) get=nullptr;
    decltype(&curl_slist_append) append=nullptr;decltype(&curl_slist_free_all) free_list=nullptr;bool initialized=false;
    template<class T>void sym(T& f,const char* n){f=reinterpret_cast<T>(dlsym(lib,n));if(!f)fail("REMOTE_TRANSPORT_UNAVAILABLE","required HTTPS transport API missing");}
    Curl(){try{
        for(const auto* path:{"/usr/lib/x86_64-linux-gnu/libcurl.so.4","/lib64/libcurl.so.4","/usr/lib64/libcurl.so.4","/lib/x86_64-linux-gnu/libcurl.so.4"}){
            std::error_code ec;auto p=std::filesystem::canonical(path,ec);if(ec)continue;auto f=p.string();if(!(f.starts_with("/usr/lib/")||f.starts_with("/usr/lib64/")||f.starts_with("/lib/")||f.starts_with("/lib64/")))continue;
            lib=dlopen(f.c_str(),RTLD_NOW|RTLD_LOCAL);if(lib)break;}
        if(!lib)fail("REMOTE_TRANSPORT_UNAVAILABLE","trusted system libcurl unavailable");
        sym(init,"curl_global_init");sym(cleanup,"curl_global_cleanup");sym(info,"curl_version_info");sym(easy_init,"curl_easy_init");sym(easy_cleanup,"curl_easy_cleanup");sym(set,"curl_easy_setopt");sym(perform,"curl_easy_perform");sym(get,"curl_easy_getinfo");sym(append,"curl_slist_append");sym(free_list,"curl_slist_free_all");
        const auto* v=info(CURLVERSION_FIRST);if(!v||v->version_num<0x075500||!(v->features&CURL_VERSION_SSL))fail("REMOTE_TRANSPORT_UNAVAILABLE","modern TLS libcurl runtime unavailable");
        if(init(CURL_GLOBAL_DEFAULT)!=CURLE_OK)fail("REMOTE_TRANSPORT_UNAVAILABLE","cannot initialize HTTPS transport");initialized=true;
    }catch(...){if(lib)dlclose(lib);lib=nullptr;throw;}}
    ~Curl(){if(initialized)cleanup();if(lib)dlclose(lib);}
};
struct CurlTransfer {const Request& req;const Cancel& cancel;Result& result;Clock::time_point end;S body;unsigned header_bytes=0;bool overflow=false,encoded=false;};
// These callbacks enter through libcurl's C ABI. Even allocation
// failure while inspecting a response must become a transport failure,
// never an exception unwinding through the native C library.
size_t curl_body(char* data,size_t sz,size_t n,void* ptr) noexcept {
    try{
        auto& x=*static_cast<CurlTransfer*>(ptr);
        if(sz&&n>std::numeric_limits<size_t>::max()/sz)return 0;
        auto size=sz*n;if(size>x.req.max_response_bytes-x.body.size()){x.overflow=true;return 0;}
        if(stopped(x.cancel)||Clock::now()>=x.end)return 0;
        x.body.append(data,size);return size;
    }catch(...){return 0;}
}
size_t curl_header(char* data,size_t sz,size_t n,void* ptr) noexcept {
    try{
        auto& x=*static_cast<CurlTransfer*>(ptr);
        if(sz&&n>std::numeric_limits<size_t>::max()/sz)return 0;
        auto size=sz*n;if(size>header_limit-x.header_bytes){x.overflow=true;return 0;}
        x.header_bytes+=unsigned(size);if(stopped(x.cancel)||Clock::now()>=x.end)return 0;
        V line(data,size);auto colon=line.find(':');
        if(colon!=V::npos&&lower(line.substr(0,colon))=="content-encoding"){
            auto value=trim(line.substr(colon+1));if(value.ends_with("\r\n"))value.remove_suffix(2);
            if(lower(trim(value))!="identity"){x.encoded=true;return 0;}
        }
        return size;
    }catch(...){return 0;}
}
int curl_progress(void* ptr,curl_off_t,curl_off_t,curl_off_t,curl_off_t sent) noexcept {
    try{
        auto& x=*static_cast<CurlTransfer*>(ptr);
        if(sent>0)x.result.body_bytes_sent=std::min<std::uint64_t>(std::uint64_t(sent),x.req.body.size());
        x.result.request_body_sent=x.result.body_bytes_sent==x.req.body.size();
        return stopped(x.cancel)||Clock::now()>=x.end;
    }catch(...){return 1;}
}
void https(const Request& req,Clock::time_point end,const Cancel& cancel,Result& r){
    check_deadline(end,cancel,r);if(req.ca_pem.empty())fail("REMOTE_TRANSPORT_UNAVAILABLE","explicit verified TLS trust bytes required");Curl curl;auto* h=curl.easy_init();if(!h)fail("REMOTE_TRANSPORT_UNAVAILABLE","HTTPS session unavailable");
    struct Easy {Curl& c;CURL* h;curl_slist* list=nullptr;~Easy(){if(list)c.free_list(list);c.easy_cleanup(h);}} easy{curl,h};
    auto header=[&](const S& s){auto* next=curl.append(easy.list,s.c_str());if(!next)fail("TRANSPORT_ERROR","HTTP header allocation failed");easy.list=next;};
    header("Content-Type: application/json");header("Accept: application/json");header("Accept-Encoding: identity");header("Connection: close");if(!req.bearer.empty())header("Authorization: Bearer "+req.bearer);
    CurlTransfer transfer{req,cancel,r,end,{}};
    auto opt=[&](CURLoption option,auto value){if(curl.set(h,option,value)!=CURLE_OK)fail("REMOTE_TRANSPORT_UNAVAILABLE","required pinned HTTPS option unsupported");};
    opt(CURLOPT_URL,req.url.c_str());opt(CURLOPT_PROTOCOLS_STR,"https");opt(CURLOPT_REDIR_PROTOCOLS_STR,"https");opt(CURLOPT_FOLLOWLOCATION,0L);opt(CURLOPT_MAXREDIRS,0L);
    opt(CURLOPT_PROXY,"");opt(CURLOPT_NOPROXY,"*");opt(CURLOPT_PRE_PROXY,"");opt(CURLOPT_NETRC,long(CURL_NETRC_IGNORED));opt(CURLOPT_UNRESTRICTED_AUTH,0L);
    opt(CURLOPT_SSL_VERIFYPEER,1L);opt(CURLOPT_SSL_VERIFYHOST,2L);opt(CURLOPT_SSLVERSION,long(CURL_SSLVERSION_TLSv1_2));
    // Explicit reviewed CA bytes are the entire configured trust source.
    // Disable ambient certificate directories/native trust options.
    opt(CURLOPT_CAPATH,static_cast<const char*>(nullptr));opt(CURLOPT_SSL_OPTIONS,0L);curl_blob ca{const_cast<char*>(req.ca_pem.data()),req.ca_pem.size(),CURL_BLOB_COPY};opt(CURLOPT_CAINFO_BLOB,&ca);
    opt(CURLOPT_NOSIGNAL,1L);opt(CURLOPT_CONNECTTIMEOUT_MS,long(req.timeout_ms));opt(CURLOPT_TIMEOUT_MS,long(req.timeout_ms));opt(CURLOPT_HTTP_VERSION,long(CURL_HTTP_VERSION_1_1));opt(CURLOPT_FRESH_CONNECT,1L);opt(CURLOPT_FORBID_REUSE,1L);opt(CURLOPT_HTTP_CONTENT_DECODING,0L);
    opt(CURLOPT_POST,1L);opt(CURLOPT_HTTPHEADER,easy.list);opt(CURLOPT_POSTFIELDS,req.body.data());opt(CURLOPT_POSTFIELDSIZE_LARGE,curl_off_t(req.body.size()));
    opt(CURLOPT_WRITEFUNCTION,&curl_body);opt(CURLOPT_WRITEDATA,&transfer);opt(CURLOPT_HEADERFUNCTION,&curl_header);opt(CURLOPT_HEADERDATA,&transfer);opt(CURLOPT_NOPROGRESS,0L);opt(CURLOPT_XFERINFOFUNCTION,&curl_progress);opt(CURLOPT_XFERINFODATA,&transfer);
    check_deadline(end,cancel,r);r.attempts=1;r.network_attempted=true;auto status=curl.perform(h);
    long code=0;curl.get(h,CURLINFO_RESPONSE_CODE,&code);if(code>=0&&code<=999)r.http_status=unsigned(code);curl_off_t sent=0;curl.get(h,CURLINFO_SIZE_UPLOAD_T,&sent);if(sent>0)r.body_bytes_sent=std::min<std::uint64_t>(uint64_t(sent),req.body.size());r.request_body_sent=r.body_bytes_sent==req.body.size();
    check_deadline(end,cancel,r);if(transfer.overflow)fail("RESPONSE_TOO_LARGE","HTTPS response exceeds configured cap");if(transfer.encoded)fail("RESPONSE_INVALID","compressed HTTPS response refused");if(status!=CURLE_OK)fail(status==CURLE_OPERATION_TIMEDOUT?"TIMEOUT":"TRANSPORT_ERROR","HTTPS transport, certificate or endpoint validation failed");
    if(code!=200)fail("HTTP_ERROR","HTTPS model endpoint did not return HTTP 200");char* content=nullptr;char* actual=nullptr;
    if(curl.get(h,CURLINFO_CONTENT_TYPE,&content)!=CURLE_OK||!content||lower(trim(V(content).substr(0,V(content).find(';'))))!="application/json"||curl.get(h,CURLINFO_EFFECTIVE_URL,&actual)!=CURLE_OK||!actual||req.url!=actual)fail("RESPONSE_INVALID","HTTPS response type or exact endpoint differs");
    validate_response(transfer.body,req.bearer);r.response=std::move(transfer.body);r.status="RECEIVED";
}
#endif
}
Endpoint endpoint(V mode,V url){
    if(url.empty()||url.size()>2048||url.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-._~:/[]")!=V::npos)invalid("invalid or noncanonical URL characters");
    auto sep=url.find("://");if(sep==V::npos)invalid("absolute endpoint required");Endpoint e;e.url=url;e.scheme=url.substr(0,sep);
    if((mode=="loopback"&&e.scheme!="http")||(mode=="https"&&e.scheme!="https")||(mode!="loopback"&&mode!="https"))invalid("transport mode and scheme differ");
    V rest=url.substr(sep+3);auto slash=rest.find('/');if(slash==V::npos||!slash)invalid("explicit endpoint path required");V authority=rest.substr(0,slash),path=rest.substr(slash);e.authority=authority;e.path=path;
    if(path.find("//")!=V::npos||path.find("/../")!=V::npos||path.ends_with("/..")||path.find("/./")!=V::npos||path.ends_with("/."))invalid("noncanonical endpoint path");
    V host,port;if(authority.front()=='['){auto end=authority.find(']');if(end==V::npos)invalid("bad address bracket");host=authority.substr(1,end-1);e.ipv6=true;if(end+1<authority.size()){if(authority[end+1]!=':')invalid("bad port delimiter");port=authority.substr(end+2);}}
    else{auto col=authority.find(':');host=authority.substr(0,col);if(col!=V::npos)port=authority.substr(col+1);if(host.empty()||host.front()=='.'||host.back()=='.'||host.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789.-")!=V::npos||host.find("..")!=V::npos)invalid("noncanonical host");}
    if(e.ipv6&&(host!="::1"))invalid("only explicit loopback IPv6 literal supported");if(mode=="loopback"&&(host!="127.0.0.1"&&host!="::1"))invalid("local model must be literal loopback");
    if(port.empty()){if(mode=="loopback"||authority.ends_with(':'))invalid("explicit valid loopback port required");e.port=443;}
    else{e.port=number(port,65535);if(!e.port||port!=std::to_string(e.port))invalid("noncanonical port");}e.host=host;return e;
}
std::string https_capability(){
#ifdef SVUT_AI_DYNAMIC_CURL
    return "optional_system_https_runtime";
#else
    return "unavailable_no_validated_https_transport";
#endif
}
Result send(const Request& req,const Cancel& cancel){Result r;try{auto ep=endpoint(req.mode,req.url);if(req.body.empty()||req.body.size()>absolute_limit||req.max_response_bytes<1||req.max_response_bytes>absolute_limit||req.timeout_ms<100||req.timeout_ms>120000)fail("TRANSPORT_ERROR","invalid bounded transport request");
    if(!req.bearer.empty()&&(req.mode!="https"||req.bearer.size()>4096||req.bearer.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-._~+/=")!=S::npos))fail("TRANSPORT_ERROR","invalid ephemeral bearer credential");
    auto end=Clock::now()+std::chrono::milliseconds(req.timeout_ms);check_deadline(end,cancel,r);
    if(req.mode=="loopback")local(req,ep,end,cancel,r);
#ifdef SVUT_AI_DYNAMIC_CURL
    else https(req,end,cancel,r);
#else
    else fail("REMOTE_TRANSPORT_UNAVAILABLE","no validated HTTPS transport on this platform");
#endif
}catch(const Fail& e){r.status=e.status;r.error=e.message;r.response.clear();}catch(...){r.status="TRANSPORT_ERROR";r.error="transport setup or response failure";r.response.clear();}return r;}
}
