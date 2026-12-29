#include "sim/wave_jump.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include "mini_wave_fixture.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#define CHECK(x) do {if(!(x))throw std::runtime_error("D05 line "+std::to_string(__LINE__)+": " #x);}while(false)
namespace fs=std::filesystem;
using namespace svut;
using namespace svut::wave_jump;
using J=nlohmann::json;
int main(int argc,char** argv)try{
    CHECK(argc==2);auto root=fs::absolute(sv::path_from_utf8(argv[1])).lexically_normal();
    fs::create_directories(root);root=fs::canonical(root);
    const std::string dir="run-11111111-2222-4333-8444-555555555555",run="run-a",task="case_00042";
    auto output=root/"sim"/"wave"/dir;auto logs=root/"sim"/"log"/dir;
    fs::create_directories(output);fs::create_directories(logs);
    auto log=logs/("sim_"+task+".log"), wave=output/("wave_"+task+".vcd");
    auto [raw,first]=mini_wave_fixture::events();
    mini_wave_fixture::put(log,raw);mini_wave_fixture::put(wave,mini_wave_fixture::vcd());
    auto index=std::make_shared<events::Index>(events::index_file(sv::utf8(log),events::deep_limit));
    const auto full=capture_artifact(sv::utf8(wave));CHECK(full.sha256==sha256_file(wave)&&full.kind==ArtifactKind::file);
    Source source{run,task,dir,sha256(raw),full,{}};
    auto serialized=encode_source(sv::utf8(root),source);
    CHECK(serialized.at("schema")=="svut.wave-jump.v1");
    auto decoded=decode_source(sv::utf8(root),serialized,run,task,dir,sha256(raw));
    CHECK(decoded.wave.path==sv::utf8(wave)&&decoded.wave.sha256==full.sha256);
    auto reject=[&](auto fn){bool failed=false;try{fn();}catch(const std::exception&){failed=true;}CHECK(failed);};
    reject([&]{decode_source(sv::utf8(root),serialized,run,"other",dir,sha256(raw));});
    auto traversal=serialized;traversal["wave"]["path"]="../wave.vcd";
    reject([&]{decode_source(sv::utf8(root),traversal,run,task,dir,sha256(raw));});
    wave_jump::Context ctx{decoded,{{"clk","top.clk","clk",true},{"bus","top.bus","actual",false}},{}};
    auto location=inspect(index,first,sv::utf8(log),ctx);
    CHECK(location.original_verified&&location.wave_verified&&location.event->seq==first);
    CHECK(location.actual_time_fs==405000000ull&&location.precision_fs==1000000ull);
    CHECK(location.hierarchy.size()==2&&location.hierarchy[0]=="top.clk"&&location.hierarchy[1]=="top.bus[3:0]");
    CHECK(location.manual.find("405000000 fs")!=std::string::npos&&location.manual.find("top.bus[3:0]")!=std::string::npos);
    // Exact 64-bit values, including beyond double integer precision; no
    // flooring, signed tool overflow, or guessed precision.
    CHECK(decimal_time(18446744073709551615ull,1000000ull)=="18446744073709.551615");
    CHECK(exact_ticks(9007199254740993000ull,1000)==9007199254740993ull);
    CHECK(!exact_ticks(1001,1000)&&!exact_ticks(std::numeric_limits<std::uint64_t>::max(),1));
    // Same-size/mtime replacement must not retain proof.
    auto original=mini_wave_fixture::vcd();auto changed=original;
    auto at=changed.find("0clk");CHECK(at!=changed.npos);changed[at]='1';
    const auto mtime=fs::last_write_time(wave);
    mini_wave_fixture::put(wave,changed);fs::last_write_time(wave,mtime);
    auto stale=inspect(index,first,sv::utf8(log),ctx);CHECK(stale.original_verified&&!stale.wave_verified);
    mini_wave_fixture::put(wave,original);
    CHECK(inspect(index,first,sv::utf8(log),ctx).wave_verified);
    auto wrong=ctx;wrong.source->event_sha256=std::string(64,'0');
    CHECK(!inspect(index,first,sv::utf8(log),wrong).wave_verified);
    auto logChanged=raw;auto pos=logChanged.find("sig000");CHECK(pos!=logChanged.npos);logChanged[pos]='x';
    const auto logTime=fs::last_write_time(log);mini_wave_fixture::put(log,logChanged);fs::last_write_time(log,logTime);
    CHECK(!inspect(index,first,sv::utf8(log),ctx).original_verified);
    mini_wave_fixture::put(log,raw);
    index=std::make_shared<events::Index>(events::index_file(sv::utf8(log),events::deep_limit));
    reject([&]{capture_artifact(sv::utf8(wave),{12,1});});
    // Deterministic full directory digest; changing a middle file with the
    // same size/mtime, adding an empty directory and symlinks are observable.
    auto db=root/"sim"/"design 中文.db";fs::create_directories(db/"nested");mini_wave_fixture::put(db/"nested"/"part","12345");
    auto proof=capture_artifact(sv::utf8(db),database_budget);CHECK(proof.kind==ArtifactKind::tree&&verify_artifact(proof,database_budget));
    auto dbTime=fs::last_write_time(db/"nested"/"part");
    mini_wave_fixture::put(db/"nested"/"part","54321");fs::last_write_time(db/"nested"/"part",dbTime);
    CHECK(!verify_artifact(proof,database_budget));mini_wave_fixture::put(db/"nested"/"part","12345");
    CHECK(verify_artifact(proof,database_budget));fs::create_directory(db/"empty");CHECK(!verify_artifact(proof,database_budget));fs::remove(db/"empty");
    std::error_code symlinkError;fs::create_symlink(wave,db/"forbidden",symlinkError);
    if(!symlinkError){CHECK(!verify_artifact(proof,database_budget));fs::remove(db/"forbidden");}
    auto executable=root/"fixture 中文 viewer";mini_wave_fixture::put(executable,"fixture executable bytes");
    const std::string script=sv::utf8(root/"jump 中文.tcl"),signal=sv::utf8(root/"group 中文.txt"),receipt=sv::utf8(root/"receipt 中文.txt");
    Profile p{Viewer::gtkwave,sv::utf8(executable),sha256_file(executable),"GTKWave fixture 3.3.115","controlled fixture","gtkwave_tcl",{},{}};
    auto gt=plan(location,p,script,signal,receipt);
    CHECK(gt.mode==Mode::jump&&gt.argv==std::vector<std::string>({"--dump",sv::utf8(wave),"--script",script}));
    CHECK(gt.script.find("gtkwave::setMarker")!=std::string::npos&&gt.script.find("gtkwave::getMarker")!=std::string::npos&&gt.script.find("405000000")!=std::string::npos);
    mini_wave_fixture::put(sv::path_from_utf8(script),gt.script);
    CHECK(plan(stale,p,script,signal,receipt).mode==Mode::manual);
    p.viewer=Viewer::uvd;p.protocol="qualified_argv";p.unit_fs=1000;p.argv={"--fixture-db","@database@","--fixture-wave","@wave@","--fixture-time","@time@","--fixture-group","@signals@"};
    CHECK(plan(location,p,script,signal,receipt).mode==Mode::manual); // No original USDB+DB.
    auto usdb=output/("wave_"+task+".usdb");mini_wave_fixture::put(usdb,"USDB fixture bytes");
    auto commercial=source;commercial.wave=capture_artifact(sv::utf8(usdb));commercial.database=proof;commercial.precision_fs=1000;
    auto u=inspect(index,first,sv::utf8(log),{commercial,ctx.hints,{}});
    CHECK(u.wave_verified);
    auto noPrecision=commercial;noPrecision.precision_fs.reset();
    auto unknown=inspect(index,first,sv::utf8(log),{noPrecision,ctx.hints,{}});
    CHECK(unknown.wave_verified&&!unknown.precision_fs&&plan(unknown,p,script,signal,receipt).mode==Mode::manual);
    auto openOnly=p;openOnly.protocol="open_only";openOnly.argv={"-d","@database@","-u","@wave@"};
    CHECK(plan(unknown,openOnly,script,signal,receipt).mode==Mode::open_only);
    auto uplan=plan(u,p,script,signal,receipt);
    CHECK(uplan.mode==Mode::jump&&uplan.argv[1]==sv::utf8(db)&&uplan.argv[3]==sv::utf8(usdb)&&uplan.argv[5]=="405000"&&uplan.argv[7]==signal);
    auto fsdb=output/("wave_"+task+".fsdb");mini_wave_fixture::put(fsdb,"FSDB fixture bytes");
    commercial.wave=capture_artifact(sv::utf8(fsdb));commercial.database.reset();
    auto v=inspect(index,first,sv::utf8(log),{commercial,ctx.hints,{}});
    p.viewer=Viewer::verdi;p.argv={"--fixture-wave","@wave@","--fixture-time","@time@","--fixture-group","@signals@"};
    auto vplan=plan(v,p,script,signal,receipt);CHECK(vplan.mode==Mode::jump&&vplan.argv[1]==sv::utf8(fsdb)&&vplan.argv[3]=="405000");
    p.unit_fs=10000000;CHECK(plan(v,p,script,signal,receipt).mode==Mode::manual);
    p.program_sha256=std::string(64,'0');CHECK(plan(v,p,script,signal,receipt).mode==Mode::manual);
    auto missing=inspect(index,first,sv::utf8(log),{std::nullopt,{},"未捕获完整波形",sha256(raw)});
    CHECK(!inspect(index,first,sv::utf8(log),{}).original_verified);
    CHECK(missing.original_verified&&!missing.wave_verified&&missing.manual.find("405000000 fs")!=std::string::npos);
    std::cout<<"D05 full-file/tree provenance, scope, decimal conversion, actual VCD metadata, stale negatives and controlled viewer argv PASS\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
