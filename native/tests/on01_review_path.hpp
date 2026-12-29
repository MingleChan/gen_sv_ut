#pragma once
#include "ux03_visible_paths.hpp"
#include <QJsonDocument>

// Existing import regressions now wait for the real, read-only preflight
// visible on the same form before requesting the original create action.
namespace on01_routes {
inline bool chooseCandidate(QComboBox* box,const QString& name,bool byData=true){
    if(!box||!box->isVisible()||!box->isEnabled())return false;
    const auto wanted=byData?box->findData(name):box->findText(name);
    if(wanted<0||!ux02_routes::mouse(box))return false;
    auto* view=box->view();
    if(!view||!QTest::qWaitFor([&]{return view->isVisible()&&view->viewport()->isVisible();},2000))return false;
    auto item=box->model()->index(wanted,box->modelColumn(),box->rootModelIndex());
    if(!item.isValid())return false;
    view->scrollTo(item,QAbstractItemView::EnsureVisible);
    QTest::qWait(QApplication::doubleClickInterval()+50);
    auto p=view->visualRect(item).center();
    if(view->indexAt(p)!=item||!ux02_routes::hit(view->viewport(),p))return false;
    QTest::mouseMove(view->viewport(),p);QTest::mouseClick(view->viewport(),Qt::LeftButton,{},p);
    return QTest::qWaitFor([&]{return !view->isVisible();},2000);
}

inline bool inspect(QWidget* dialog,bool ready,const QString& reason={}){
    auto* recheck=dialog->findChild<QPushButton*>("newProjectRecheck");
    auto* buttons=dialog->findChild<QDialogButtonBox*>();
    auto* status=dialog->findChild<QLabel*>("newProjectStatus");
    auto* detail=dialog->findChild<QPlainTextEdit*>("newProjectImportDetails");
    if(!recheck||!buttons||!status||!detail||!ux02_routes::mouse(recheck))return false;
    auto* ok=buttons->button(QDialogButtonBox::Ok);
    if(!ok)return false;
    const auto good=QTest::qWaitFor([&]{
        if(!dialog->isVisible()||ok->isEnabled()!=ready)return false;
        if(!ready)return !reason.isEmpty()&&status->text().contains(reason);
        const auto* canonical=dialog->findChild<QCheckBox*>("newProjectCanonical");
        if(canonical&&!canonical->isChecked())return status->text().contains("旧版");
        const auto report=QJsonDocument::fromJson(detail->toPlainText().toUtf8()).object();
        return report["schema"]=="svut.import.v1"&&report["ready"]==true&&report["review_digest"].toString().size()==64;
    },10000);
    if(!good)qWarning()<<"ON01 original import review did not reach expected state"<<ready<<reason<<status->text()<<detail->toPlainText().left(400);
    return good;
}
}
