#pragma once
#include "ux02_visible_routes.hpp"
#include "sim/audit.hpp"
#include "sim/judge.hpp"
#include <sstream>

// Compare the mounted surface with the same execution's original bytes.
namespace on04 {
using svut::desktop::Window;
using Json=nlohmann::json;

inline QString text(Window& w,const char* id) {
    auto* label=w.findChild<QLabel*>(id);
    return label && label->isVisible() && !label->visibleRegion().isEmpty()?label->text():QString{};
}
inline bool summary(Window& w,const Json& judgment,const Json& audit,const QString& identity) {
    auto rows=audit.at("obligations");
    for(const auto& field:audit.at("fields"))rows.push_back(field);
    auto matches=[&](const char* key,const char* id,const char* top) {
        const auto wanted=QString::fromStdString(judgment.at(key).get<std::string>());
        return text(w,id).contains(wanted)&&text(w,top).contains(wanted);
    };
    const auto counts=text(w,"on04ResultCounts");
    for(const auto& [key,name]:QList<QPair<const char*,QString>>{{"required","应检"},{"checked","已检"},{"missed","漏检"}}) {
        qulonglong n=0;
        for(const auto& row:rows)n+=row.at(key).get<qulonglong>();
        if(!counts.contains(name+" "+(rows.empty()?QString("未知"):QString::number(n))))return false;
    }
    return text(w,"on04ResultIdentity").contains(identity)
        && matches("execution","on04ResultExecution","trustExecution")
        && matches("audit","on04ResultAudit","trustAudit")
        && matches("qualification","on04ResultQualification","trustQualification")
        && !text(w,"on04ResultUnverified").isEmpty() && !text(w,"on04ResultNext").isEmpty()
        && !text(w,"on04ResultApplicability").isEmpty();
}
inline bool details(Window& w,const Json& original) {
    auto* more=w.findChild<QToolButton*>("on04ResultDetails");
    if(!more||!ux02_routes::mouse(more))return false;
    auto* edit=w.findChild<QPlainTextEdit*>("on04ResultOriginalJson");
    if(!edit||!edit->isReadOnly()||!QTest::qWaitFor([&]{return edit->isVisible()&&!edit->visibleRegion().isEmpty();},2000))
        return false;
    if(Json::parse(edit->toPlainText().toStdString())!=original)return false;
    return ux02_routes::mouse(more)&&!edit->isVisible();
}
inline void report(Window& w) {
    for(auto name:{"on04ResultIdentity","on04ResultExecution","on04ResultAudit","on04ResultQualification",
                   "on04ResultCounts","on04ResultUnverified","on04ResultNext","on04ResultApplicability",
                   "trustExecution","trustAudit","trustQualification","trustApplicability"})
        qInfo().noquote()<<name<<text(w,name);
}
}
