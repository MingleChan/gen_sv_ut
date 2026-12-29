#pragma once
// UX03 independent controlled fixtures, not commercial simulator qualification.
// These helpers provide real generated projects, an independent expected
// table, and a physical Icarus DUT behind a local controlled UVS-shaped
// adapter. All writes are in a test-owned QTemporaryDir. No product hooks.
#include "gui/run_history.hpp"
#include "sim/table_check.hpp"
#include "core/sv_text.hpp"
#include <QtCore>
#include <atomic>
#include <filesystem>

namespace ux03_fixture {
using namespace svut::desktop;
using Json=nlohmann::json;
inline QByteArray read(const QString& p) {
    QFile f(p);if(!f.open(QIODevice::ReadOnly))qFatal("UX03 fixture cannot read");return f.readAll();
}
inline void write(const QString& p,const QByteArray& b) {
    if(!QDir().mkpath(QFileInfo(p).absolutePath()))qFatal("UX03 fixture cannot create dir");
    QFile f(p);if(!f.open(QIODevice::WriteOnly|QIODevice::Truncate)||f.write(b)!=b.size())qFatal("UX03 fixture cannot write");
}
inline void executable(const QString& p,const QByteArray& b) {
    write(p,b);if(!QFile::setPermissions(p,QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner))
        qFatal("UX03 fixture cannot set adapter mode");
}
inline QByteArray command(const QString& cli,const QStringList& args,int timeout=30000) {
    QProcess p;p.start(cli,args);
    if(!p.waitForFinished(timeout)||p.exitStatus()!=QProcess::NormalExit||p.exitCode()!=0)
        qFatal("UX03 real CLI fixture failed: %s",qPrintable(QString::fromUtf8(p.readAllStandardError()).left(750)));
    return p.readAllStandardOutput();
}
inline QMap<QString,QByteArray> fingerprint(const QString& path,bool allowDraft=false,bool allowRunArtifacts=false) {
    QMap<QString,QByteArray> out;QDir root(path);QDirIterator it(path,QDir::AllEntries|QDir::Hidden|QDir::System|QDir::NoDotAndDotDot,QDirIterator::Subdirectories);
    while(it.hasNext()){
        auto p=it.next();const auto rel=root.relativeFilePath(p);auto f=it.fileInfo();
        if(allowDraft&&rel=="ut_gui_config.json")continue;
        if(allowRunArtifacts&&(rel=="sim/log"||rel.startsWith("sim/log/")||rel.startsWith("sim/.svut")))continue;
        if(f.isSymLink())out[rel]="link:"+f.symLinkTarget().toUtf8();
        else if(f.isFile())out[rel]=QCryptographicHash::hash(read(p),QCryptographicHash::Sha256).toHex()+":"+QByteArray::number(f.lastModified().toMSecsSinceEpoch());
        else out[rel]=f.isDir()?"D":"other";
    }
    return out;
}
struct Projects {
    QString base, cli,iv,vvp,source,unbound,missing,tableReady,tableInvalid,hot,hotRtl,hotHead,hotBench,trace,delay,started,release,bad;
    Projects(const QString& b,const QString& c,const QString& i,const QString& v,const QString& standard,const QString& f2)
        :base(b),cli(c),iv(i),vvp(v),source(b+"/standard/increment.sv"),unbound(b+"/unbound/project"),missing(b+"/missing/project"),
        tableReady(b+"/f2-ready/project"),tableInvalid(b+"/f2-invalid/project"),hot(b+"/hot/project"),
        hotRtl(b+"/hot/rtl/increment.sv"),hotHead(b+"/hot/rtl/deep/step.svh"),hotBench(b+"/hot/check.sv"),
        trace(b+"/hot/trace"),delay(b+"/hot/delay"),started(b+"/hot/started"),release(b+"/hot/release"),bad(b+"/hot/bad-evidence") {
        write(source,read(standard));
        auto bindingSource=base+"/unbound/pending_binding.sv";
        write(bindingSource,R"sv(module pending_binding(input logic phase_a, phase_b, clear_a, signal_i, output logic signal_o);
always_ff @(posedge phase_a or negedge clear_a) if(!clear_a) signal_o<=1'b0; else signal_o<=signal_i;
endmodule
)sv");
        command(cli,{"project-ir","create",bindingSource,unbound});
        const auto unboundIr=Json::parse(read(unbound+"/svut.project.json").toStdString());
        if(!unboundIr.at("clock_domains").at(0).at("virtual").get<bool>()||
           !unboundIr.at("resets").at(0).at("virtual").get<bool>())qFatal("unbound fixture not actually unbound");
        command(cli,{"project-ir","create",source,missing});
        const auto missingIr=Json::parse(read(missing+"/svut.project.json").toStdString());
        if(missingIr.at("clock_domains").at(0).at("virtual").get<bool>()||
           !missingIr.at("instructions").empty())qFatal("no-check fixture is not a physically bound default project");
        for(const auto& [name,p]:QList<QPair<QString,QString>>{{"f2-ready",tableReady},{"f2-invalid",tableInvalid}}){
            auto root=base+"/"+name;
            for(auto rel:{"top.f","rtl/inputs.f","rtl/sat_add13.sv"})write(root+"/"+rel,read(f2+"/"+rel));
            command(cli,{"project-ir","create",root+"/top.f",p,"-m","sat_add13","--clk","clk","--rst","rst_n","--edge","posedge","--rst_pol","low"});
            const auto ir=Json::parse(read(p+"/svut.project.json").toStdString());
            const auto shape=Json::parse(command(cli,{"backend","table-layout",p}).toStdString());
            Json table={{"schema","svut.table.v1"},{"binding",shape.at("binding")},{"latency",2},
                {"input_valid","in_valid"},{"output_valid","out_valid"},{"masks",{{"result","0x1fff"}}},
                {"rows",Json::array({{{"in_valid","1"},{"a","1"},{"b","2"},{"result","3"}},
                                     {{"in_valid","1"},{"a","4095"},{"b","1"},{"result","4095"}},
                                     {{"in_valid","1"},{"a","-4096"},{"b","-1"},{"result","-4096"}},
                                     {{"in_valid","1"},{"a","-3"},{"b","2"},{"result","-1"}}})}};
            if(p==tableInvalid)table["rows"][1]["result"]="4096"; // true invalid signed expectation
            bool valid=false;
            try{valid=svut::table_check::compile(ir,table).required==4;}catch(const std::exception&){}
            if(valid!=(p==tableReady))qFatal("fixture table validity disagrees with independent expectation");
            write(p+"/svut.table.json",QByteArray::fromStdString(table.dump(2)+"\n"));
        }
        setupHot();
    }
    void setupHot(){
        write(hotRtl,R"sv(`include "defs.svh"
module increment #(parameter W=16) (input logic clk,rst_n,in_valid,
 input logic [W-1:0] din,output logic [W-1:0] dout, output logic out_valid);
 assign out_valid=in_valid;
 assign dout = in_valid ? din + `STEP : '0;
endmodule
)sv");
        write(QFileInfo(hotRtl).absolutePath()+"/defs.svh","`include \"deep/step.svh\"\n");
        write(hotHead,"`define STEP 16'd2\n");
        command(cli,{"project-ir","create",hotRtl,hot});
        const auto ir=Json::parse(read(hot+"/svut.project.json").toStdString());
        const auto shape=Json::parse(command(cli,{"backend","table-layout",hot}).toStdString());
        // A valid saved independent check is necessary for UX03 readiness.
        // This input table does not consume results from the faulty DUT.
        const Json table={{"schema","svut.table.v1"},{"binding",shape.at("binding")},{"latency",0},
            {"input_valid","in_valid"},{"output_valid","out_valid"},{"masks",{{"dout","0xffff"}}},
            {"rows",Json::array({{{"in_valid","1"},{"din","40"},{"dout","41"}}})}};
        if(svut::table_check::compile(ir,table).required!=1)qFatal("hot fixture independent table invalid");
        write(hot+"/svut.table.json",QByteArray::fromStdString(table.dump(2)+"\n"));
        // Existing real E08 methodology: independent expected 41; faulty
        // DUT produces 42, then true external header revision fixes it.
        write(hotBench,R"sv(module check;
logic clk=0,rst_n=1,in_valid=1;
logic [15:0] din=40,dout;logic out_valid;
increment dut(.*);
initial begin #1;
 if(dout!==16'd41) begin
  $display("[SVUT_ISSUE_V1] KIND=DIFF CH=ADD TXN=1 CYCLE=1 FIELD=dout EXP=0x0029 ACT=0x%04h",dout);
  $display("[SVUT_FIELD_V1] CH=ADD FIELD=dout REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=1");
  $display("[SVUT_FIELDS_END_V1] COUNT=1");
  $display("[TB_TOP] SIMULATION FAIL");
 end else begin
  $display("[SVUT_FIELD_V1] CH=ADD FIELD=dout REQUIRED=1 CHECKED=1 MISSED=0 UNKNOWN=0 DIFF=0");
  $display("[SVUT_FIELDS_END_V1] COUNT=1");
  $display("[TB_TOP] SIMULATION PASS");
 end
 $finish;
end
endmodule
)sv");
        for(const auto& [key,val]:QList<QPair<QByteArray,QString>>{{"UX03_RTL",hotRtl},{"UX03_BENCH",hotBench},{"UX03_IV",iv},{"UX03_VVP",vvp},
            {"UX03_TRACE",trace},{"UX03_DELAY",delay},{"UX03_STARTED",started},{"UX03_RELEASE",release},{"UX03_BAD",bad}})
            qputenv(key,QFile::encodeName(val));
        // The fixture runs real Icarus and never impersonates site-qualified
        // commercial UVS. Bad-evidence variant is an actual error/no audit.
        executable(base+"/bin/uvs",R"sh(#!/bin/sh
set -eu
printf 'compile\n' >> "$UX03_TRACE"
"$UX03_IV" -g2012 -grelative-include -s check -o ux03.vvp "$UX03_RTL" "$UX03_BENCH"
cat > uvsim <<'SIM'
#!/bin/sh
set -eu
log=; take=0; seed=; case_name=; txn=
for a do
 if [ "$take" = log ];then log=$a;take=0;continue;fi
 if [ "$take" = seed ];then seed=$a;take=0;continue;fi
 case "$a" in -logfile) take=log;; -fixed_seed) take=seed;; +TC=*) case_name=${a#*=};; +TXN_NUM=*) txn=${a#*=};; esac
done
printf 'sim %s %s %s\n' "$case_name" "$seed" "$txn" >> "$UX03_TRACE"
mkdir -p "$(dirname "$log")"
if [ -f "$UX03_DELAY" ];then
 : > "$UX03_STARTED"
 n=0
 while [ ! -f "$UX03_RELEASE" ] && [ "$n" -lt 150 ]; do sleep 0.1; n=$((n+1)); done
 if [ ! -f "$UX03_RELEASE" ];then exit 7;fi
fi
if [ -f "$UX03_BAD" ];then
 printf 'controlled adapter: actual evidence unavailable\n' > "$log"
 cat "$log";exit 7
fi
tmp=$(mktemp ./ux03-vvp.XXXXXX)
trap 'rm -f "$tmp"' EXIT HUP INT TERM
cat > "$tmp" <<'UX03_PAYLOAD'
SIM
cat ux03.vvp >> uvsim
cat >> uvsim <<'SIM'
UX03_PAYLOAD
"$UX03_VVP" "$tmp" > "$log"
cat "$log"
SIM
rm ux03.vvp
chmod +x uvsim
)sh");
        qputenv("PATH",QFile::encodeName(base+"/bin")+":"+qgetenv("PATH"));
    }
    void gateRun()const{QFile::remove(started);QFile::remove(release);write(delay,"wait\n");}
    void releaseRun()const{write(release,"release\n");QFile::remove(delay);}
    qsizetype simulations()const{return QFileInfo::exists(trace)?read(trace).count("sim "):0;}
    void makeBad()const{write(bad,"actual missing evidence\n");}
    void clearBad()const{QFile::remove(bad);}
    void fixDataPath()const{write(hotHead,"`define STEP 16'd1\n");}
    void breakInterface()const{
        auto txt=read(hotRtl);if(!txt.contains("output logic [W-1:0] dout"))qFatal("invalid interface fixture");
        txt.replace("output logic [W-1:0] dout","output logic [W-2:0] dout");write(hotRtl,txt);
    }
};
}
