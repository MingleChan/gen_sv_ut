#include "gui/reproduction.hpp"
#include "core/generator.hpp"
#include "core/dpi_model.hpp"
#include "core/project_ir.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include "sim/sim.hpp"
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QStandardPaths>

namespace svut::desktop {

QString runProfile(const QString& mode,bool wave,bool coverage) {
    return mode+"/"+QString::number(wave)+"/"+QString::number(coverage);
}

bool SourceSnapshot::usable() const {
    static const QRegularExpression digest("\\A[0-9a-f]{64}\\z");
    static const QRegularExpression legal("\\A(normal|debug|coverage)/[01]/[01]\\z");
    return problem.isEmpty() && legal.match(profile).hasMatch() && digest.match(state).hasMatch()
        && digest.match(make).hasMatch() && digest.match(inputs).hasMatch() && digest.match(options).hasMatch();
}

QString SourceSnapshot::difference(const SourceSnapshot& current) const {
    if (!usable()) return problem.isEmpty()?QStringLiteral("原记录缺少完整输入指纹"):problem;
    QStringList differences;
    if (make!=current.make) differences<<"Makefile";
    if (state!=current.state) differences<<"工程参数或配置";
    if (inputs!=current.inputs) differences<<"源码、文件列表或仿真工具";
    if (options!=current.options) differences<<"宏或运行选项";
    if (profile!=current.profile) differences<<"运行模式、波形或覆盖开关";
    if (!current.usable()) differences<<(!current.problem.isEmpty()?current.problem:"当前指纹不完整");
    return differences.join("、");
}

// Offline inspection of the stock recipe, without invoking make (even a dry run
// can evaluate commands). Unsupported configurations remain runnable as current.
SourceSnapshot captureSource(const QString& root,const QString& profile) {
    SourceSnapshot out;
    out.profile=profile;
    try {
        QFile state(root+"/.ut-state.json"), make(root+"/sim/Makefile");
        if (!state.open(QIODevice::ReadOnly) || !make.open(QIODevice::ReadOnly)) {
            out.problem="缺少工程元数据或 Makefile";
            return out;
        }
        const auto meta=state.readAll(), recipe=make.readAll();
        const auto name=QJsonDocument::fromJson(meta)["dut"]["module"].toString().toStdString();
        out.state=QString::fromStdString(sha256(meta.toStdString()));
        out.make=QString::fromStdString(sha256(recipe.toStdString()));
        const auto projectPath=sv::path_from_utf8(root.toStdString());
        const auto canonical=std::filesystem::is_regular_file(projectPath/ir::filename)?ir::load(projectPath):ir::Json::object();
        const bool f09=canonical.contains("extensions")&&dpi_model::enabled(canonical);
        std::string modelInput;
        if(f09){dpi_model::verify_files(canonical);modelInput=dpi_model::identity(canonical).dump();}
        if (name.empty() || recipe.toStdString()!=builtin_makefile(name,f09) ||
            QFileInfo::exists(root+"/sim/GNUmakefile")
#ifndef Q_OS_WIN
            || QFileInfo::exists(root+"/sim/makefile")
#endif
            ) {
            out.problem="自定义构建规则未核验";
            return out;
        }
        const auto env=QProcessEnvironment::systemEnvironment();
        for (const auto* key:{"MAKEFLAGS","GNUMAKEFLAGS","MFLAGS","MAKEFILES","SKIP_COMP","F09_DPI_LINK_FLAGS"}) {
            if (!env.value(key).isEmpty()) {
                out.problem="存在外部构建覆盖项 "+QString::fromLatin1(key);
                return out;
            }
        }
        QJsonObject options;
        for (const auto* key:{"DEFINES","VERBOSITY","EXTRA_ARGS","WAVE","COV","VERDI_HOME","LD_LIBRARY_PATH"})
            if (env.contains(key)) options.insert(key,env.value(key));
        const auto makePath=QStandardPaths::findExecutable("make");
        const auto makeTool=sim::executable_id(sv::path_from_utf8(makePath.toStdString()));
        sim::Args inputsArgs={"uvs","-filelist","../rtl/rtl.f","-filelist","../tb/tb.f"};
        if(f09)inputsArgs.push_back("svut_dpi_bridge.cpp");
        const auto inputs=sim::reproduction_fingerprint(sv::path_from_utf8((root+"/sim").toStdString()),inputsArgs);
        if (inputs.empty() || makeTool.empty()) {
            out.problem="仿真工具或源码依赖无法核验";
            return out;
        }
        out.inputs=QString::fromStdString(sha256(inputs+makeTool+modelInput));
        out.options=QString::fromStdString(sha256(QJsonDocument(options).toJson(QJsonDocument::Compact).toStdString()));
    } catch (const std::exception&) {
        out.problem="读取复现输入失败";
    }
    return out;
}
} // namespace svut::desktop
