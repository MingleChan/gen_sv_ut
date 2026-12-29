#include "gui/wave_context.hpp"
#include "core/project_ir.hpp"
#include "core/project.hpp"
#include "core/elastic_protocol.hpp"
#include "core/sv_text.hpp"
#include "sim/trust_identity.hpp"
#include <QFile>
#include <QFileInfo>
#include <QDateTime>
#include <algorithm>
#include <filesystem>
#include <set>

namespace svut::desktop {
std::vector<mini_wave::SignalHint> boundWaveHints(const QString& root,const nlohmann::json& proof,const QString& expectedRun) try {
    using J=nlohmann::json;
    if(!trust::valid_run(proof,expectedRun.toStdString()) || root.isEmpty()) return {};
    const auto& origin=proof.at("origin");
    if(!trust::verified(origin)) return {};
    const auto canonical=std::filesystem::canonical(sv::path_from_utf8(root.toUtf8().toStdString()));
    const auto utf8=canonical.generic_u8string();
    if(origin.at("project_key")!=sha256(std::string(utf8.begin(),utf8.end()))) return {};
    const auto path=QFileInfo(root).canonicalFilePath()+"/svut.project.json";
    const QFileInfo before(path);
    // This context binding runs on selection; limit IO and do not hash a
    // large or unrelated source on the GUI thread. The wave worker handles VCD.
    constexpr qint64 maxIr=1024*1024;
    if(!before.isFile()||before.isSymLink()||before.canonicalFilePath()!=path||
       before.size()<=0||before.size()>maxIr) return {};
    const auto size=before.size();const auto written=before.lastModified();
    QFile file(path);if(!file.open(QIODevice::ReadOnly))return {};
    const auto bytes=file.read(maxIr+1);
    const QFileInfo after(path);
    if(bytes.size()!=size||after.size()!=size||after.lastModified()!=written||
       after.isSymLink()||after.canonicalFilePath()!=path) return {};
    const std::string_view raw(bytes.constData(),static_cast<std::size_t>(bytes.size()));
    const J material={{"document",sha256(raw)}};
    if(origin.at("categories").at("ir")!=sha256(material.dump())) return {};
    auto document=ir::parse(raw,"D10 original IR controls");
    ir::validate(document,"D10 original IR controls");
    if(document.at("project_id")!=origin.at("project_id")||
       document.at("dut").at("parameter_set_id")!=origin.at("parameter_id")) return {};
    std::vector<mini_wave::SignalHint> out;std::set<std::string> names;
    auto add=[&](const std::string& name,const std::string& role,bool fixed){
        if(!name.empty()&&names.insert(name).second&&out.size()<mini_wave::max_fixed)
            out.push_back({name,{},role,fixed});
    };
    for(const auto& clock:document.at("clock_domains"))add(clock.at("name").get<std::string>(),"时钟",true);
    for(const auto& reset:document.at("resets"))add(reset.at("name").get<std::string>(),"复位",true);
    if(elastic::enabled(document)){
        const auto p=elastic::presentation(document);
        for(const auto& role:{std::pair{"request_valid","握手 请求 valid"},std::pair{"request_ready","握手 请求 ready"},
                              std::pair{"response_valid","握手 响应 valid"},std::pair{"response_ready","握手 响应 ready"}})
            if(p.contains(role.first)&&p.at(role.first).is_string()) add(p.at(role.first).get<std::string>(),role.second,true);
    }
    // Generic VCD rows are discovered by the parser, not picked by similar
    // names. A fixed-latency project has no declared valid/ready handshake.
    return out;
} catch(const std::exception&) {return {};}

mini_wave::Context waveContext(const QString& root,const nlohmann::json& proof,const QString& run,const QString& task,
                               const QString& wavePath,const QByteArray& fullVcd,const QByteArray& logDigest) {
    mini_wave::Context result;
    result.hints=boundWaveHints(root,proof,run);
    if(!wavePath.isEmpty()&&fullVcd.size()==32&&logDigest.size()==32&&!run.isEmpty()&&!task.isEmpty()){
        result.wave=mini_wave::WaveSource{wavePath.toUtf8().toStdString(),fullVcd.toHex().toStdString(),
            logDigest.toHex().toStdString(),run.toUtf8().toStdString(),task.toUtf8().toStdString()};
    } else result.reason="原始 VCD 缺失、未留下全 SHA-256 或缺少同任务事件指纹；按原始事件降级";
    return result;
}
wave_jump::Context waveJumpContext(const QString& root,const nlohmann::json& proof,const QString& run,
    const QString& task,const QString& directory,const QString& wavePath,const QByteArray& fullVcd,
    const QByteArray& logDigest,const nlohmann::json& originalSource) {
    wave_jump::Context context;
    context.hints=boundWaveHints(root,proof,run);
    context.reason="未留下原始全量波形/数据库指纹，或同任务日志未采集；只能手工定位";
    const auto canonical=QFileInfo(root).canonicalFilePath();
    if(canonical.isEmpty()||run.isEmpty()||task.isEmpty()||directory.isEmpty()||logDigest.size()!=32)return context;
    try {
        const auto project=canonical.toUtf8().toStdString();
        const auto log=logDigest.toHex().toStdString();
        context.original_event_sha256=log;
        if(!originalSource.is_null()) {
            context.source=wave_jump::decode_source(project,originalSource,run.toStdString(),
                task.toStdString(),directory.toStdString(),log);
        } else if(!wavePath.isEmpty() && fullVcd.size()==32) {
            // Old full D10 VCD receipt is sufficient. It is still the old
            // digest, not a hash of today's path. Decoder checks scope.
            wave_jump::Source old{run.toStdString(),task.toStdString(),directory.toStdString(),log,
                {wavePath.toUtf8().toStdString(),fullVcd.toHex().toStdString(),wave_jump::ArtifactKind::file,0,0},{}};
            context.source=wave_jump::decode_source(project,wave_jump::encode_source(project,old),
                old.run,old.task,old.directory,old.event_sha256);
        }
        if(context.source)context.reason.clear();
    } catch(const std::exception&) {context.source.reset();context.reason="原始波形凭据不完整或不属于当前任务；拒绝自动关联";}
    return context;
}

}
