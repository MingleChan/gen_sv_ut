#include "on01_review_path.hpp"
#include "gui/window.hpp"
#include <QtWidgets>
#include <QTest>

namespace {
bool write(const QString& path,const QByteArray& bytes) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size();
}
QString read(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly)?QString::fromUtf8(file.readAll()):QString();
}
}
#define CHECK(c) do { if (!(c)) { qCritical()<<__LINE__<<#c; return 1; } } while(false)

int main(int argc,char** argv) {
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
#ifdef Q_OS_UNIX
    qputenv("XDG_DATA_HOME",QFile::encodeName(tmp.filePath("data")));
    qputenv("XDG_CONFIG_HOME",QFile::encodeName(tmp.filePath("config")));
#endif
    QApplication app(argc,argv);
    CHECK(argc==1);
    const auto nested=tmp.filePath("子目录 leaf");
    CHECK(QDir().mkpath(nested));
    const auto helper=nested+"/helper design.sv";
    const auto child=nested+"/nested list.f";
    const auto top=tmp.filePath("top design.sv");
    const auto list=tmp.filePath("root list.f");
    const auto root=tmp.filePath("统一 工程");
    CHECK(write(helper,R"sv(module edge_helper #(parameter W=9)(
        input logic [W-1:0] a,b, output logic [W:0] sum);
        assign sum={1'b0,a}+{1'b0,b};
    endmodule
)sv"));
    CHECK(write(top,R"sv(module edge_dut #(parameter W=9)(
        input logic clk_a,clk_b,rst_n,valid_i,
        input logic [W-1:0] a,b,
        output logic valid_o,output logic [W:0] result);
        wire [W:0] sum;
        edge_helper #(.W(W)) helper_inst(.a(a),.b(b),.sum(sum));
        always_ff @(negedge clk_b or negedge rst_n)
            if(!rst_n) begin valid_o<=0;result<=0;end
            else begin valid_o<=valid_i;result<=sum;end
    endmodule
    // A second genuine independent root makes omission of the top unsafe.
    // A unique top may now be inferred by ON01; ambiguity still must block.
    module other_top; endmodule
)sv"));
    CHECK(write(child,"\"helper design.sv\"\n"));
    CHECK(write(list,QString("-F \"%1\"\n\"top design.sv\"\n")
        .arg(QDir(tmp.path()).relativeFilePath(child)).toUtf8()));

    svut::desktop::Window window;
    window.resize(1360,850);
    window.show();
    auto* create=window.findChild<QAction*>("newProjectAction");
    CHECK(create && create->isEnabled());
    int step=0;
    bool defaultCanonical=false,missingTopBlocked=false,configurationVerified=false;
    QString problem;
    QTimer timer;
    QObject::connect(&timer,&QTimer::timeout,&window,[&]{
        const QSignalBlocker suppressReentry(&timer);
        auto* modal=app.activeModalWidget();
        if (!modal) return;
        if (step==0) {
            auto* chooser=qobject_cast<QFileDialog*>(modal);
            if (!chooser) return;
            auto* file=chooser->findChild<QLineEdit*>("fileNameEdit");
            if (!file) {problem="missing file picker";chooser->reject();return;}
            ++step;
            if(!ux03_routes::chooseImportFile(chooser,list)){problem="filelist picker actual input";chooser->reject();}
            return;
        }
        if (step==1 && modal->objectName()=="newProjectSetup") {
            auto* source=modal->findChild<QLineEdit*>("newProjectSource");
            auto* module=modal->findChild<QLineEdit*>("newProjectModule");
            auto* path=modal->findChild<QLineEdit*>("newProjectPath");
            auto* canonical=modal->findChild<QCheckBox*>("newProjectCanonical");
            auto* clock=modal->findChild<QLineEdit*>("newProjectClock");
            auto* edge=modal->findChild<QComboBox*>("newProjectEdge");
            auto* reset=modal->findChild<QLineEdit*>("newProjectReset");
            auto* polarity=modal->findChild<QComboBox*>("newProjectPolarity");
            auto* status=modal->findChild<QLabel*>("newProjectStatus");
            auto* buttons=modal->findChild<QDialogButtonBox*>();
            if (!source || !module || !path || !canonical || !clock || !edge ||
                !reset || !polarity || !status || !buttons || !buttons->button(QDialogButtonBox::Ok)) {
                problem="missing named generation controls";modal->close();return;
            }
            if(!ux03_routes::openAdvanced(modal)){problem="advanced settings not physically reachable";modal->close();return;}
            defaultCanonical=canonical->isChecked() && !canonical->isEnabled() &&
                source->isReadOnly() && QFileInfo(source->text()).canonicalFilePath()==
                    QFileInfo(list).canonicalFilePath() && clock->isEnabled() && reset->isEnabled();
            if (!defaultCanonical || !module->text().isEmpty()) {
                problem="filelist not forced to default canonical format";modal->close();return;
            }
            // Reject a missing top through the actual dialog before configuring
            // the valid launch. The GUI must not start CLI or create a root.
            if(!ux03_routes::enterText(path,root)||!on01_routes::inspect(modal,false,"顶层")){
                problem="target / ambiguous-top preflight not physically reachable";modal->close();return;
            }
            missingTopBlocked=modal->isVisible() && status->text().contains("顶层") &&
                status->text().contains("edge_dut")&&status->text().contains("other_top")&&
                !buttons->button(QDialogButtonBox::Ok)->isEnabled()&&!QFileInfo::exists(root);
            if (!missingTopBlocked) {problem="missing top did not block launch";modal->close();return;}
            if(!on01_routes::chooseCandidate(modal->findChild<QComboBox*>("newProjectTopCandidates"),"edge_dut")||
               module->text()!="edge_dut"||!ux03_routes::enterText(clock,"clk_b")){
                problem="top / clock selection inaccessible";modal->close();return;
            }
            edge->setCurrentText("negedge");
            reset->setText("rst_n");
            polarity->setCurrentText("low");
            configurationVerified=canonical->isChecked() && edge->currentText()=="negedge" &&
                polarity->currentText()=="low" && module->text()=="edge_dut" &&
                clock->text()=="clk_b" && reset->text()=="rst_n";
            ++step;
            if(!on01_routes::inspect(modal,true)||!ux02_routes::mouse(buttons->button(QDialogButtonBox::Ok))){problem="canonical submit not physically reachable";modal->close();return;}
        } else if (auto* warning=qobject_cast<QMessageBox*>(modal)) {
            problem=warning->text();
            warning->reject();
        }
    });
    QTimer::singleShot(15000,&timer,[&]{
        if (!timer.isActive()) return;
        problem="generation watchdog (no completed GUI configuration)";
        if (auto* modal=app.activeModalWidget()) modal->close();
    });
    timer.start(40);
    CHECK(ux03_routes::openImport(window));
    timer.stop();
    CHECK(problem.isEmpty() && step==2 && defaultCanonical && missingTopBlocked && configurationVerified);
    CHECK(QTest::qWaitFor([&]{return !window.loading() && window.project()==root;},10000));
    CHECK(QFileInfo::exists(root+"/.ut-state.json") && QFileInfo::exists(root+"/svut.project.json"));

    // This is the actual disk product of Studio's menu -> Qt launcher -> CLI
    // generation, not an independently constructed project or an adapter echo.
    QJsonParseError parse;
    const auto parsed=QJsonDocument::fromJson(read(root+"/svut.project.json").toUtf8(),&parse);
    CHECK(parse.error==QJsonParseError::NoError && parsed.isObject());
    const auto ir=parsed.object();
    const auto dut=ir.value("dut").toObject();
    CHECK(ir.value("schema").toString()=="svut.project.v1" && !ir.value("project_id").toString().isEmpty());
    CHECK(dut.value("module").toString()=="edge_dut");
    const auto clocks=ir.value("clock_domains").toArray(), resets=ir.value("resets").toArray();
    CHECK(clocks.size()==1 && resets.size()==1);
    CHECK(clocks.at(0).toObject().value("name").toString()=="clk_b" &&
          clocks.at(0).toObject().value("edge").toString()=="negedge" &&
          !clocks.at(0).toObject().value("virtual").toBool());
    CHECK(resets.at(0).toObject().value("name").toString()=="rst_n" &&
          resets.at(0).toObject().value("polarity").toString()=="low");
    QHash<QString,QString> paths;
    QSet<QString> lists;
    for (const auto& value:ir.value("sources").toArray()) {
        auto row=value.toObject();
        const auto sourcePath=QFileInfo(row.value("path").toString()).canonicalFilePath();
        paths.insert(row.value("id").toString(),sourcePath);
        if (row.value("kind").toString()=="filelist") lists.insert(sourcePath);
    }
    const auto order=dut.value("source_order").toArray();
    CHECK(order.size()==2 &&
        paths.value(order.at(0).toString())==QFileInfo(helper).canonicalFilePath() &&
        paths.value(order.at(1).toString())==QFileInfo(top).canonicalFilePath() &&
        paths.value(dut.value("source_id").toString())==QFileInfo(top).canonicalFilePath());
    CHECK(lists.contains(QFileInfo(list).canonicalFilePath()) &&
          lists.contains(QFileInfo(child).canonicalFilePath()));
    const auto rtl=read(root+"/rtl/rtl.f");
    CHECK(rtl.contains(QFileInfo(helper).canonicalFilePath()) &&
          rtl.indexOf(QFileInfo(helper).canonicalFilePath())<rtl.indexOf(QFileInfo(top).canonicalFilePath()));
    const auto vif=read(root+"/tb/env/dut_if.sv");
    const auto driver=read(root+"/tb/env/dut_driver.sv");
    const auto monitor=read(root+"/tb/env/dut_monitor.sv");
    const auto sva=read(root+"/tb/sva/dut_sva.sv");
    CHECK(vif.contains("clocking drv_cb @(negedge clk_b)") &&
          vif.contains("clocking mon_cb @(negedge clk_b)") &&
          !vif.contains("clocking drv_cb @(posedge clk_b)") &&
          !vif.contains("clocking mon_cb @(posedge clk_b)"));
    CHECK(driver.contains("@(vif.mon_cb);") && driver.contains("vif.drv_cb.a <= txn.a;"));
    CHECK(monitor.contains("@(vif.mon_cb);") && monitor.contains("in_txn.a = vif.mon_cb.a;"));
    CHECK(sva.contains("property p_no_xz_result;\n        @(negedge clk_b) disable iff (!rst_n)") &&
          sva.contains("a_no_xz_result: assert property (p_no_xz_result)") &&
          !sva.contains("@(posedge clk_b)"));
    window.selectPageKey("ports");
    QTest::qWait(30);
    CHECK(window.project()==root && !window.loading());
    if (const auto shot=qEnvironmentVariable("SVUT_CANONICAL_GENERATION_SCREENSHOT");!shot.isEmpty())
        CHECK(window.grab().save(shot));
    qInfo()<<"Studio menu canonical nested filelist PASS"<<dut.value("module").toString()
           <<clocks.at(0).toObject().value("name").toString()<<clocks.at(0).toObject().value("edge").toString();
    CHECK(window.close());
    return 0;
}
