#include "ux03_acceptance_fixture.hpp"
#include <QCoreApplication>
using namespace ux03_fixture;
int main(int argc,char** argv){
 QCoreApplication app(argc,argv); QTemporaryDir temp;
 if(argc!=6||!temp.isValid())return 2;
 Projects p(temp.path(),argv[1],argv[2],argv[3],argv[4],argv[5]);
 if(!QDir::setCurrent(p.hot+"/sim"))return 3;
 const QString tool=temp.filePath("bin/uvs"),bin=p.hot+"/sim/uvsim",log=p.hot+"/sim/test-run.log";
 command(tool,{});
 p.gateRun();QProcess first;first.start(bin,{"-logfile",log,"-fixed_seed","00041","+TC=tc_sanity","+TXN_NUM=1"});
 QElapsedTimer elapsed;elapsed.start();while(!QFileInfo::exists(p.started)&&elapsed.elapsed()<5000)QThread::msleep(20);
 if(!QFileInfo::exists(p.started)||first.state()==QProcess::NotRunning||p.simulations()!=1)return 4;
 p.releaseRun();if(!first.waitForFinished(10000)||first.exitCode()!=0)return 5;
 auto failure=read(log);if(!failure.contains("KIND=DIFF")||!failure.contains("EXP=0x0029 ACT=0x002a"))return 6;
 qInfo().noquote()<<"actual physical failed DUT output:\n"+failure;
 p.fixDataPath();command(tool,{});auto passed=command(bin,{"-logfile",log,"-fixed_seed","00041","+TC=tc_sanity","+TXN_NUM=1"});
 if(!passed.contains("SIMULATION PASS")||!passed.contains("DIFF=0")||p.simulations()!=2)return 7;
 qInfo().noquote()<<"actual corrected DUT output:\n"+passed;
 p.makeBad();QProcess bad;bad.start(bin,{"-logfile",log,"-fixed_seed","00041","+TC=tc_sanity","+TXN_NUM=1"});
 if(!bad.waitForFinished(10000)||bad.exitCode()!=7||read(log).contains("[SVUT_FIELD")||p.simulations()!=3)return 8;
 qInfo()<<"controlled real missing evidence exit7; exact 3 physical adapter calls";
 qInfo()<<"fixture-only probe; no GUI or commercial qualification claim";
 return 0;
}
