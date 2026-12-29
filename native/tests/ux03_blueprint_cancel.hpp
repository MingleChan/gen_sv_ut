#pragma once
#include "gui/blueprint_panel.hpp"
#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTest>

// Mounted Blueprint at the initial selection; use the real product CLI and
// Icarus. Discard a *successful* run while active, demonstrating that a
// valid physical record does not override the user's cancellation at the UI.
inline bool ux03BlueprintDiscardsRealResult(svut::desktop::BlueprintPanel& panel,
                                             const QString& newRoot){
    auto b=[&](const char* id){return panel.findChild<QPushButton*>(id);};
    auto* dest=panel.findChild<QLineEdit*>("blueprintDestination");
    auto* result=panel.findChild<QPlainTextEdit*>("blueprintResult");
    auto* status=panel.findChild<QLabel*>("blueprintStatus");
    if(!dest||!result||!status)return false;
    auto state=[&]{return panel.property("blueprintState").toString();};
    auto wait=[&](const char* phase){return QTest::qWaitFor([&]{return state()==phase;},60000);};
    auto mouse=[&](QWidget* w){
        if(!w||!w->isVisible()||!w->isEnabled())return false;
        const auto p=w->rect().center();
        auto* hit=QApplication::widgetAt(w->mapToGlobal(p));
        if(!w->visibleRegion().contains(p)||(hit!=w&&!w->isAncestorOf(hit)))return false;
        QTest::mouseClick(w,Qt::LeftButton,Qt::NoModifier,p);return true;
    };
    auto count=[&]{
        int n=0;for(auto* w:panel.findChildren<QPushButton*>())
            if(w->isVisible()&&w->isEnabled()&&w->property("blueprintPrimary").toBool())++n;
        return n;
    };
    if(!mouse(dest))return false;
    QTest::keyClick(dest,Qt::Key_A,Qt::ControlModifier);
    // Fixture dir contains only writable local ASCII on every platform; like
    // the regular journey this changes only an editable input, not a handler.
    QApplication::clipboard()->setText(newRoot);
    QTest::keyClick(dest,Qt::Key_V,Qt::ControlModifier);
    if(dest->text()!=newRoot||result->isVisible()||count()!=1||!mouse(b("blueprintGenerate"))||
       !wait("generated")||count()!=1||!mouse(b("blueprintPreview"))||!wait("previewed")||
       count()!=1||!mouse(b("blueprintRun"))||!panel.isWorking())return false;
    if(b("blueprintRun")->isVisible()||b("blueprintGenerate")->isVisible()||dest->isEnabled()||
       !mouse(b("blueprintCancel"))||!panel.isWorking()||b("blueprintCancel")->isEnabled()||
       !wait("cancelled")||panel.isWorking())return false;
    auto record=QJsonDocument::fromJson(result->toPlainText().toUtf8()).object();
    if(record.value("status").toString()!="smoke_pass"||record.value("formal_signoff")!=false||
       !status->text().contains("CANCELLED")||!status->text().contains("不可签核")||
       b("blueprintRun")->isVisible()||b("blueprintOpen")->isVisible()||!b("blueprintPreview")->isEnabled())return false;
    QString report=record.value("report").toString();
    if(report.isEmpty())return false;
    const auto diskResult=QDir(newRoot).filePath(report);
    // CLI names the report file. Its raw result remains physically
    // readable; the desktop decision does not erase or rewrite that result.
    QFile f(diskResult);
    if(!f.open(QIODevice::ReadOnly))return false;
    auto saved=QJsonDocument::fromJson(f.readAll()).object();
    qInfo()<<"UX03 blueprint discard"<<state()<<report<<"real record"<<saved.value("status");
    return saved.value("status")==record.value("status")&&saved.value("formal_signoff")==false;
}
