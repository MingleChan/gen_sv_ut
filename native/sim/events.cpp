#include "sim/events.hpp"
#include "core/sv_text.hpp"
#include "third_party/json.hpp"
#include "third_party/picosha2.h"
#include <algorithm>
#include <array>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>
#ifndef _WIN32
#include <sys/stat.h>
#else
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
namespace svut::events {
namespace {
using Json=nlohmann::json;
using std::string;
using std::string_view;
bool count(string_view text,std::uint64_t& value) {
    if (text.empty()) return false;
    auto end=text.data()+text.size();
    const auto r=std::from_chars(text.data(),end,value);
    return r.ec==std::errc{} && r.ptr==end;
}
bool token(string_view text) {
    return !text.empty() && text.size()<=1024 && std::all_of(text.begin(),text.end(),
        [](unsigned char c){ return c>=0x21 && c<=0x7e && c!='"' && c!='\\'; });
}
bool one_of(string_view value,std::initializer_list<string_view> options) {
    return std::find(options.begin(),options.end(),value)!=options.end();
}
bool name(const Json& v,string& dst,bool nullable=false) {
    if (v.is_null()) return nullable;
    if (!v.is_string()) return false;
    dst=v.get<string>();
    return token(dst);
}
bool number(const Json& v,std::optional<std::uint64_t>& dst,bool nullable=false,bool decimal=false) {
    if (v.is_null()) return nullable;
    if (decimal && v.is_string()) {
        std::uint64_t n;
        if (!count(v.get_ref<const string&>(),n)) return false;
        dst=n;
    } else if (!decimal && v.is_number_unsigned()) dst=v.get<std::uint64_t>();
    else return false;
    return true;
}
bool bits(const Json& v,std::optional<string>& dst,std::optional<std::uint64_t> width,bool mask=false) {
    if (v.is_null()) return true;
    if (!v.is_string() || !width) return false;
    dst=v.get<string>();
    return dst->size()==*width && dst->find_first_not_of(mask?"01":"01xz")==string::npos;
}
Json summary_json(const Summary& s) {
    return {{"schema","svut.event.v2"},{"available",s.began},{"complete",s.complete()},
        {"invalid",s.invalid},{"event_count",s.count},{"failure_count",s.failures},
        {"counts_by_kind",s.by_kind},{"counts_by_result",s.by_result},
        {"first_error",s.first?Json::parse(s.first->wire):Json(nullptr)},
        {"legacy_missing","V1 does not establish original bits, width, epoch or physical time"}};
}
struct Identity {
    bool operator==(const Identity&) const = default;
    std::uint64_t device=0, inode=0, size=0;
#ifdef _WIN32
    // Obtain all times from the same open handle. LastWriteTime alone
    // permits rewriting equal-length bytes then resetting their mtime.
    std::int64_t modified=0, changed=0;
#else
    std::filesystem::file_time_type modified;
    std::int64_t changed=0, changed_ns=0;
#endif
};
Identity identity(const std::filesystem::path& path) {
    Identity id;
    if (!std::filesystem::is_regular_file(path)) throw std::runtime_error("not an event log");
#ifdef _WIN32
    auto h=CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                       nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (h==INVALID_HANDLE_VALUE) throw std::runtime_error("cannot identify event log");
    BY_HANDLE_FILE_INFORMATION info{};
    FILE_BASIC_INFO basic{};
    const bool ok=GetFileInformationByHandle(h,&info) &&
        GetFileInformationByHandleEx(h,FileBasicInfo,&basic,sizeof(basic));
    CloseHandle(h);
    const auto lastWrite=(std::uint64_t(info.ftLastWriteTime.dwHighDateTime)<<32)|
        info.ftLastWriteTime.dwLowDateTime;
    // Unsupported filesystem metadata is not proof that the same parent
    // manifest or original raw log remains unchanged.
    if (!ok || basic.ChangeTime.QuadPart<=0 || basic.LastWriteTime.QuadPart<=0 ||
        lastWrite!=static_cast<std::uint64_t>(basic.LastWriteTime.QuadPart) ||
        (info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY))
        throw std::runtime_error("cannot verify event log change time");
    id.device=info.dwVolumeSerialNumber;
    id.inode=(std::uint64_t(info.nFileIndexHigh)<<32)|info.nFileIndexLow;
    id.size=(std::uint64_t(info.nFileSizeHigh)<<32)|info.nFileSizeLow;
    id.modified=basic.LastWriteTime.QuadPart;
    id.changed=basic.ChangeTime.QuadPart;
#else
    struct stat st{};
    if (::stat(path.c_str(),&st)) throw std::runtime_error("cannot identify event log");
    id.device=st.st_dev; id.inode=st.st_ino;
#ifdef __APPLE__
    id.changed=st.st_ctimespec.tv_sec; id.changed_ns=st.st_ctimespec.tv_nsec;
#else
    id.changed=st.st_ctim.tv_sec; id.changed_ns=st.st_ctim.tv_nsec;
#endif
    id.size=std::filesystem::file_size(path);
    id.modified=std::filesystem::last_write_time(path);
#endif
    return id;
}
string identity_key(const Identity& stamp) {
    auto out=std::to_string(stamp.device)+":"+std::to_string(stamp.inode)+":"+
        std::to_string(stamp.size)+":";
#ifdef _WIN32
    out+=std::to_string(stamp.modified)+":"+std::to_string(stamp.changed);
#else
    out+=std::to_string(stamp.modified.time_since_epoch().count())+
        ":"+std::to_string(stamp.changed)+":"+std::to_string(stamp.changed_ns);
#endif
    return out;
}
void check_cancel(const Cancel& cancel) {
    if (cancel && cancel()) throw std::runtime_error("event index cancelled");
}
template<class F>
string scan(const std::filesystem::path& path,const Identity& expected,const Cancel& cancel,F&& line) {
    if (identity(path)!=expected) throw std::runtime_error("event log replaced");
    std::ifstream input(path,std::ios::binary);
    if (!input) throw std::runtime_error("cannot open event log");
    std::array<char,65536> block;
    string pending;
    picosha2::hash256_one_by_one digest;
    while (input.read(block.data(),block.size()) || input.gcount()) {
        check_cancel(cancel);
        digest.process(block.data(),block.data()+input.gcount());
        auto remaining=string_view(block.data(),static_cast<std::size_t>(input.gcount()));
        while (!remaining.empty()) {
            const auto end=remaining.find('\n');
            auto part=remaining.substr(0,end);
            if (part.size()>max_line+1-pending.size()) throw std::runtime_error("oversized event log line");
            if (end==remaining.npos) { pending.append(part); break; }
            if (!pending.empty()) { pending.append(part); part=pending; }
            if (part.ends_with('\r')) part.remove_suffix(1);
            if (part.size()>max_line || part.find('\0')!=part.npos) throw std::runtime_error("invalid event log line");
            line(part);
            pending.clear(); remaining.remove_prefix(end+1);
        }
    }
    if (!input.eof() || input.bad()) throw std::runtime_error("event log read error");
    if (!pending.empty()) {
        if (pending.ends_with('\r')) pending.pop_back();
        if (pending.size()>max_line || pending.find('\0')!=pending.npos) throw std::runtime_error("invalid event log line");
        line(pending);
    }
    check_cancel(cancel);
    if (identity(path)!=expected) throw std::runtime_error("event log replaced/changed during indexing");
    digest.finish();
    return picosha2::get_hash_hex_string(digest);
}
// Conservative accounting includes decoded strings and container overhead.
std::size_t cost(const Event& e) { return 1024+3*e.wire.size(); }
}
bool is_protocol(string_view text) {
    // Indented records remain malformed; INFO prose mentioning a tag does not.
    while (!text.empty() && (text.front()==' ' || text.front()=='\t')) text.remove_prefix(1);
    return text.starts_with("[SVUT_EVENT");
}
string file_identity(const string& utf8Path) { return identity_key(identity(sv::path_from_utf8(utf8Path))); }
bool is_failure(string_view result) { return one_of(result,{"DIFF","UNKNOWN","SKIP","MISSING","EXTRA","VALID_X","TIMEOUT","FAIL"}); }
std::optional<Event> parse(string_view line) {
    if (!line.starts_with(row_tag) || line.size()>max_line) return {};
    line.remove_prefix(row_tag.size());
    struct FastSax : nlohmann::json_sax<Json> {
        Event e;
        std::optional<std::uint64_t> seq;
        std::optional<std::string> expected_raw, actual_raw, mask_raw;
        std::uint32_t seen=0;
        int depth=0;
        int cur=-1;
        bool ok=true, fallback=false;
        bool fail() { ok=false; return false; }
        bool null() override {
            if (depth!=1) return fail();
            switch (cur) {
            case 4: case 5: case 6: case 7: case 8: case 9: case 10: case 11:
            case 13: case 14: case 15: case 16: case 17: return true;
            default: return fail();
            }
        }
        bool boolean(bool) override { return fail(); }
        bool number_integer(number_integer_t) override { return fail(); }
        bool number_unsigned(number_unsigned_t v) override {
            if (depth!=1) return fail();
            const auto u=static_cast<std::uint64_t>(v);
            switch (cur) {
            case 3: if (!u) return fail(); seq=u; return true;
            case 5: e.epoch=u; return true;
            case 6: e.tick=u; return true;
            case 10: e.input_seq=u; return true;
            case 11: e.beat=u; return true;
            case 14: if (!u || u>16384) return fail(); e.width=u; return true;
            default: return fail();
            }
        }
        bool number_float(number_float_t,const string_t&) override { return fail(); }
        bool string(string_t& val) override {
            if (depth!=1) return fail();
            switch (cur) {
            case 0: return val=="svut.event.v2" ? true : fail();
            case 1: if (!token(val)) return fail(); e.run=std::move(val); return true;
            case 2: if (!token(val)) return fail(); e.task=std::move(val); return true;
            case 4: if (!token(val)) return fail(); e.domain=std::move(val); return true;
            case 7: {
                std::uint64_t n=0;
                if (!count(val,n)) return fail();
                e.time_fs=n; return true;
            }
            case 8: if (!token(val)) return fail(); e.region=std::move(val); return true;
            case 9: if (!token(val)) return fail(); e.channel=std::move(val); return true;
            case 12: if (!token(val)) return fail(); e.kind=std::move(val); return true;
            case 13: if (!token(val)) return fail(); e.field=std::move(val); return true;
            case 15: expected_raw=std::move(val); return true;
            case 16: actual_raw=std::move(val); return true;
            case 17: mask_raw=std::move(val); return true;
            case 18: if (!token(val)) return fail(); e.result=std::move(val); return true;
            default: return fail();
            }
        }
        bool binary(binary_t&) override { return fail(); }
        bool start_object(std::size_t) override {
            if (depth!=0) return fail();
            depth=1; return true;
        }
        bool key(string_t& k) override {
            if (depth!=1) return fail();
            int idx=-1;
            if (k=="schema") idx=0;
            else if (k=="run_id") idx=1;
            else if (k=="task_id") idx=2;
            else if (k=="event_seq") idx=3;
            else if (k=="domain") idx=4;
            else if (k=="epoch") idx=5;
            else if (k=="tick") idx=6;
            else if (k=="sim_time_fs") idx=7;
            else if (k=="sample_region") idx=8;
            else if (k=="channel") idx=9;
            else if (k=="input_seq") idx=10;
            else if (k=="beat") idx=11;
            else if (k=="event") idx=12;
            else if (k=="field") idx=13;
            else if (k=="width") idx=14;
            else if (k=="expected") idx=15;
            else if (k=="actual") idx=16;
            else if (k=="compare_mask") idx=17;
            else if (k=="result") idx=18;
            else { fallback=true; return false; }
            const auto bit=std::uint32_t(1u)<<idx;
            if (seen&bit) return fail();
            seen|=bit; cur=idx; return true;
        }
        bool end_object() override {
            if (depth!=1) return fail();
            depth=0; return true;
        }
        bool start_array(std::size_t) override { return fail(); }
        bool end_array() override { return fail(); }
        bool parse_error(std::size_t,const std::string&,const nlohmann::detail::exception&) override { return fail(); }
    };
    auto validate_event=[&](Event& e,std::optional<std::uint64_t> seq) -> std::optional<Event> {
        if (!seq || !*seq ||
            (e.width && (!*e.width || *e.width>16384)) ||
            !one_of(e.kind,{"COMPARE","OBSERVE","OFFER","ACCEPT","AVAILABLE","COMPLETE","CANCEL","TIMEOUT","DRAIN","EXPECT","ISSUE","SAMPLE"}) ||
            !one_of(e.result,{"MATCH","DIFF","UNKNOWN","SKIP","MISSING","EXTRA","VALID_X","TIMEOUT","FAIL","OK","NONE"}) ||
            (e.result=="EXTRA" && e.input_seq) ||
            (e.tick && (e.domain.empty() || !e.epoch || !e.time_fs || e.region.empty())) ||
            (e.input_seq && (e.domain.empty() || !e.epoch || e.channel.empty())) ||
            ((e.expected || e.actual || e.mask) && (e.field.empty() || !e.width))) return {};
        e.seq=*seq;
        if (e.kind=="COMPARE" || e.kind=="OBSERVE") {
            if (!e.expected || !e.actual || !e.mask || e.mask->find('1')==string::npos) return {};
            bool diff=false, unknown=false;
            for (std::size_t i=0;i<*e.width;++i) if ((*e.mask)[i]=='1') {
                auto a=(*e.expected)[i], b=(*e.actual)[i];
                diff |= a!=b;
                unknown |= a=='x'||a=='z'||b=='x'||b=='z';
            }
            if (e.kind=="COMPARE") {
                if (!one_of(e.result,{"MATCH","DIFF","UNKNOWN","SKIP"}) ||
                    (e.result=="MATCH" && (diff || unknown)) ||
                    (e.result=="DIFF" && (!diff || unknown)) ||
                    (e.result=="UNKNOWN" && !unknown)) return {};
            } else {
                if (*e.width!=1 || *e.mask!="1" || (*e.expected!="0" && *e.expected!="1") ||
                    !one_of(e.result,{"MATCH","VALID_X","MISSING","EXTRA"}) ||
                    (e.result=="MATCH" && (diff || unknown)) ||
                    (e.result=="VALID_X" && !unknown) ||
                    (e.result=="MISSING" && (*e.expected!="1" || *e.actual!="0")) ||
                    (e.result=="EXTRA" && (*e.expected!="0" || *e.actual!="1"))) return {};
            }
        }
        e.wire=line;
        return std::move(e);
    };
    FastSax sax;
    const bool parsed=Json::sax_parse(line.begin(),line.end(),&sax,Json::input_format_t::json,true);
    if (!sax.fallback) {
        if (!parsed || !sax.ok || sax.depth!=0 || sax.seen!=((1u<<19)-1u)) return {};
        auto check_bits=[&](std::optional<string>& raw,std::optional<string>& dst,bool mask) {
            if (!raw) return true;
            if (!sax.e.width || raw->size()!=*sax.e.width ||
                raw->find_first_not_of(mask?"01":"01xz")!=string::npos) return false;
            dst=std::move(raw);
            return true;
        };
        if (!check_bits(sax.expected_raw,sax.e.expected,false) ||
            !check_bits(sax.actual_raw,sax.e.actual,false) ||
            !check_bits(sax.mask_raw,sax.e.mask,true)) return {};
        return validate_event(sax.e,sax.seq);
    }
    try {
        bool duplicate=false;
        std::map<int,std::vector<string>> keys;
        auto callback=[&](int depth,Json::parse_event_t type,Json& v) {
            if (type==Json::parse_event_t::object_start) keys[depth+1].clear();
            if (type==Json::parse_event_t::key) {
                auto& k=keys[depth]; auto key=v.get<string>();
                if (std::find(k.begin(),k.end(),key)!=k.end()) duplicate=true;
                k.push_back(std::move(key));
            }
            return true;
        };
        auto j=Json::parse(line,callback);
        if (duplicate || !j.is_object() || j.at("schema")!="svut.event.v2") return {};
        Event e;
        std::optional<std::uint64_t> seq;
        if (!name(j.at("run_id"),e.run) || !name(j.at("task_id"),e.task) ||
            !number(j.at("event_seq"),seq) || !*seq ||
            !name(j.at("domain"),e.domain,true) || !number(j.at("epoch"),e.epoch,true) ||
            !number(j.at("tick"),e.tick,true) || !number(j.at("sim_time_fs"),e.time_fs,true,true) ||
            !name(j.at("sample_region"),e.region,true) ||
            !name(j.at("channel"),e.channel,true) || !number(j.at("input_seq"),e.input_seq,true) ||
            !number(j.at("beat"),e.beat,true) || !name(j.at("event"),e.kind) ||
            !name(j.at("field"),e.field,true) || !number(j.at("width"),e.width,true) ||
            (e.width && (!*e.width || *e.width>16384)) ||
            !bits(j.at("expected"),e.expected,e.width) || !bits(j.at("actual"),e.actual,e.width) ||
            !bits(j.at("compare_mask"),e.mask,e.width,true) || !name(j.at("result"),e.result)) return {};
        return validate_event(e,seq);
    } catch (const Json::exception&) { return {}; }
}
std::optional<std::pair<string,string>> Reader::line(string_view text) {
    if (!is_protocol(text)) return {};
    if (state.ended || state.invalid) { state.invalid=true; return {}; }
    if (text==begin_tag) {
        if (state.began) state.invalid=true;
        else state.began=true;
    } else if (!state.began) state.invalid=true;
    else if (text.starts_with(end_tag)) {
        std::uint64_t total;
        if (!count(text.substr(end_tag.size()),total) || total!=state.count) state.invalid=true;
        else state.ended=true;
    } else if (auto e=parse(text)) {
        if (state.count==std::numeric_limits<std::uint64_t>::max() || e->seq!=state.count+1 ||
            (state.count && (state.run!=e->run || state.task!=e->task))) {
            state.invalid=true; return {};
        }
        if (!state.count) { state.run=e->run; state.task=e->task; }
        ++state.count; ++state.by_result[e->result]; ++state.by_kind[e->kind];
        if (is_failure(e->result)) {
            ++state.failures;
            const string kind=e->result;
            const string source=(e->kind=="OBSERVE" || one_of(kind,{"EXTRA","MISSING","VALID_X"}))?"OBS":
                kind=="TIMEOUT"?"TOOL":"SCB";
            if (!state.first) state.first=std::move(e);
            return std::pair{source,kind};
        }
    } else state.invalid=true;
    return {};
}
const std::vector<Event>* Index::at(std::uint64_t tick) const {
    auto pos=window.find(tick);
    return pos==window.end()?nullptr:&pos->second;
}
Index index_file(const string& utf8Path,std::size_t deep_budget,const Cancel& cancelled,const std::optional<SourceStamp>& expected) {
    if (deep_budget>deep_limit) throw std::invalid_argument("deep trace exceeds 32MiB capacity");
    auto path=sv::path_from_utf8(utf8Path);
    const auto stamp=identity(path);
    Reader reader;
    Index index;
    index.source.identity=identity_key(stamp);
    if (expected && expected->identity!=index.source.identity)
        throw std::runtime_error("event log replaced following audit");
    index.source.digest=scan(path,stamp,cancelled,[&](string_view line){ reader.line(line); });
    if (expected && expected->digest!=index.source.digest)
        throw std::runtime_error("event log digest does not match audited bytes");
    index.summary=reader.summary();
    if (index.summary.invalid) throw std::runtime_error("invalid V2 event stream");
    if (!index.summary.began) {
        index.window_reason="legacy V1: original bits and time unavailable";
        return index;
    }
    const auto& first=index.summary.first;
    if (!first || !first->tick || !first->epoch || first->domain.empty())
        index.window_reason="no first error with observed sampling time";
    if (!index.window_reason.empty() && !deep_budget) return index;
    const auto detailDigest=scan(path,stamp,cancelled,[&](string_view line) {
        if (!line.starts_with(row_tag)) return;
        auto parsed=parse(line);
        if (!parsed) throw std::runtime_error("event log changed");
        auto& e=*parsed;
        const auto bytes=cost(e);
        if (deep_budget) {
            if (!index.deep_truncated && bytes<=deep_budget-index.deep_bytes) {
                index.deep.push_back(e); index.deep_bytes+=bytes;
            } else index.deep_truncated=true;
        }
        if (!index.window_reason.empty() || !e.tick || e.epoch!=first->epoch || e.domain!=first->domain) return;
        auto tick=*e.tick, center=*first->tick;
        if ((tick>center ? tick-center:center-tick)>radius) return;
        if (bytes>window_limit-index.window_bytes) { index.window_truncated=true; return; }
        index.window[tick].push_back(std::move(e)); index.window_bytes+=bytes;
    });
    if (detailDigest!=index.source.digest) throw std::runtime_error("event log bytes changed between index scans");
    return index;
}
std::string json(const Summary& s) { return summary_json(s).dump(); }
std::string json(const Index& i) {
    auto doc=summary_json(i.summary), window=nlohmann::json::array(), deep=window;
    for (const auto& [tick,events]:i.window) for (const auto& e:events) window.push_back(nlohmann::json::parse(e.wire));
    for (const auto& e:i.deep) deep.push_back(nlohmann::json::parse(e.wire));
    doc["source_sha256"]=i.source.digest;
    doc["window"]=std::move(window); doc["deep"]=std::move(deep);
    doc["window_reason"]=i.window_reason; doc["window_truncated"]=i.window_truncated;
    doc["deep_truncated"]=i.deep_truncated;
    return doc.dump();
}
}
