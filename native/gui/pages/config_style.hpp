#pragma once
#include <QString>

namespace svut::desktop {
// Scoped tokens for the V2 Conditions and Stimulus surfaces. The shared
// theme still owns shell typography, navigation, dialogs and all other pages.
inline QString configStyle(bool dark,int font) {
    return QString(R"css(
#instructionWorkspace, #instructionModes, #instructionConditionScroll, #configSurface, #configSurfaceBody, #configSurfaceLeft { background:%1; border:0; }
QWidget[configCard="true"] { background:%2; border:1px solid %3; border-radius:9px; }
QWidget[configClear="true"] { background:transparent; }
QLabel[configTitle="true"] { font-size:%8px; font-weight:700; }
QLabel[configStrong="true"] { font-size:%9px; font-weight:650; }
QLabel[configMuted="true"] { font-size:%10px; color:%4; background:transparent; }
#configContext { padding:0 4px; }
QWidget[configRule="true"] { background:%3; border:none; }
QWidget[configInset="true"] { background:%1; border:1px solid %3; border-radius:6px; }
QWidget[configComboFrame="true"] { background:%2; border:1px solid %3; border-radius:6px; }
#stimSignal, #stimSignal QLineEdit { border:none; background:transparent; }
#stimSignal:focus, #stimSignal QLineEdit:focus { border:none; }
#stimSignal::drop-down { border:none; width:21px; }
QLabel[configBadge="blue"], QLabel[configBadge="neutral"], QLabel[configBadge="amber"], QLabel[configBadge="green"] {
    padding:3px 7px; border-radius:4px; font-size:%10px; font-weight:500;
}
QLabel[configBadge="blue"] { background:%5; color:%6; }
QLabel[configBadge="neutral"] { background:%7; color:%4; }
QLabel[configBadge="amber"] { background:%11; color:%12; }
QLabel[configBadge="green"] { background:%13; color:%14; }
QWidget[configNotice="info"], QWidget[configNotice="success"] { border:none; border-radius:7px; }
QWidget[configNotice="info"] { background:%5; color:%6; }
QWidget[configNotice="success"] { background:%13; color:%14; }
QWidget[configNotice="success"] QLabel { color:%14; }
#constraintError, QLabel[configNotice="info"] { background:%5; padding:12px 16px; min-height:22px; }
#conditionNotice[configNotice="info"] QLabel { color:%6; }
QPushButton[configAction="primary"], QPushButton[configAction="secondary"], QPushButton[configAction="choice"],
#configAuxAction, #conditionCancel, #conditionCancelGeneration, #stimCancel {
    padding:5px 12px; min-height:23px;
}
QPushButton[configAction="primary"]:enabled { background:#244FC2; color:white; border-color:#244FC2; font-weight:650; }
QPushButton[configAction="primary"]:enabled:hover { background:#315AD1; color:white; }
QPushButton[configAction="primary"]:disabled { background:%7; color:%4; border:1px dashed %3; }
#conditionApply:disabled { background:%7; color:%4; border:1px solid %3; }
#instructionConditionsMode:checked,#instructionRmMode:checked { background:%5; border:1px solid %6; color:%6; }
QPushButton[configAction="secondary"], QPushButton[configAction="choice"]:checked {
    background:%5; border:1px solid transparent; color:%6; font-weight:650;
}
QPushButton[configAction="secondary"]:disabled, QPushButton[configAction="choice"]:disabled { background:%7; border:1px dashed %3; color:%4; }
QPushButton[configAction="link"] { border:none; background:transparent; color:%6; padding:2px 0; }
QPushButton[configAction="link"]:hover { text-decoration:underline; }
QPushButton[configAction="operator"] { padding:5px 6px; min-width:12px; min-height:23px; }
QWidget[configCode="true"], #conditionPins::item {
    font-family:"DejaVu Sans Mono", Consolas, monospace; font-size:%9px;
}
#expression:focus, #sampling:focus { border:1px solid %6; }
#expression, #sampling, #stimRangeLower, #stimRangeUpper, #stimPercentage { padding:5px 13px; min-height:26px; }
#conditionGenerated { background:%1; border:none; padding:0; }
#constraintPreview { padding:6px 10px; }
#conditionPins { border:none; border-radius:0; padding:0; gridline-color:%3; }
#conditionPins::item { padding:0 11px; background:%2; }
#conditionPins::item:selected { background:%5; }
#workingTable[configTable="instruction"], #workingTable[configTable="stimulus"] {
    background:%2; selection-background-color:%5; border:1px solid %3; border-radius:8px;
    alternate-background-color:%2; outline:0;
}
#workingTable[configTable="stimulus"] { border:0; border-radius:0; }
#conditionPins QHeaderView::section, QTableView[configTable="instruction"] QHeaderView::section,
QTableView[configTable="stimulus"] QHeaderView::section {
    background:%7; color:%4; border:none; border-bottom:1px solid %3; padding:0 10px; min-height:36px; font-weight:400; font-size:%10px;
}
)css").arg(dark?"#101B2B":"#F3F6FB",dark?"#192940":"#FFFFFF",dark?"#364A66":"#D2DDEE",
             dark?"#B1C2DA":"#536981",dark?"#254372":"#E7EEFD",dark?"#B5CCFF":"#244FC2",
             dark?"#21344D":"#EFF3F9").arg(font+3).arg(font).arg(font-1)
        .arg(dark?"#4A3721":"#FFF2D9",dark?"#FFD08A":"#965200",
             dark?"#123D37":"#E1F4ED",dark?"#83E6CC":"#087459");
}
}
