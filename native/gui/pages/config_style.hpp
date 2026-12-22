#pragma once
#include <QString>

namespace svut::desktop {
// Scoped tokens for the V2 Conditions and Stimulus surfaces. The shared
// theme still owns shell typography, navigation, dialogs and all other pages.
inline QString configStyle(bool dark,int font) {
    return QString(R"css(
#instructionWorkspace, #instructionModes, #instructionConditionScroll, #configSurface, #configSurfaceRoot, #configSurfaceBody, #configSurfaceLeft, #instructionPage, #globalSamplingSection, #instructionPageSplit, #instructionListHost { background:%1; border:0; }
QWidget[configCard="true"] { background:%2; border:1px solid %3; border-radius:10px; }
QWidget#globalSamplingCard { background:%2; border:1px solid %3; border-left:3px solid %14; border-radius:10px; }
QWidget[configClear="true"] { background:transparent; }
QLabel[configTitle="true"] { font-size:%8px; font-weight:700; }
QLabel[configStrong="true"] { font-size:%9px; font-weight:600; }
QLabel[configMuted="true"] { font-size:%10px; color:%4; background:transparent; }
#configContext { padding:0 4px; }
QWidget[configRule="true"] { background:%3; border:none; }
QWidget[configInset="true"] { background:%1; border:1px solid %3; border-radius:7px; }
QWidget[configComboFrame="true"] { background:%2; border:1px solid %3; border-radius:7px; }
#stimSignal, #stimSignal QLineEdit { border:none; background:transparent; }
#stimSignal:focus, #stimSignal QLineEdit:focus { border:none; }
#stimSignal::drop-down { border:none; width:21px; }
QLabel[configBadge="blue"], QLabel[configBadge="neutral"], QLabel[configBadge="amber"], QLabel[configBadge="green"], QLabel[configBadge="emerald"] {
    padding:2px 8px; border-radius:5px; font-size:%10px; font-weight:600;
}
QLabel[configBadge="blue"] { background:%5; color:%6; }
QLabel[configBadge="neutral"] { background:%7; color:%4; }
QLabel[configBadge="amber"] { background:%11; color:%12; }
QLabel[configBadge="green"], QLabel[configBadge="emerald"] { background:%13; color:%14; }
QWidget[configNotice="info"], QWidget[configNotice="success"] { border:none; border-radius:7px; }
QWidget[configNotice="info"] { background:%5; color:%6; }
QWidget[configNotice="success"] { background:%13; color:%14; }
QWidget[configNotice="success"] QLabel { color:%14; }
#constraintError, QLabel[configNotice="info"] { background:%5; padding:10px 14px; min-height:22px; }
#conditionNotice[configNotice="info"] QLabel { color:%6; }
QPushButton[configAction="primary"], QPushButton[configAction="secondary"], QPushButton[configAction="choice"],
#configAuxAction, #conditionCancel, #conditionCancelGeneration, #stimCancel {
    padding:4px 11px; min-height:22px;
}
QPushButton[configAction="primary"]:enabled { background:%15; color:white; border-color:%15; font-weight:600; }
QPushButton[configAction="primary"]:enabled:hover { background:#1E40AF; border-color:#1E40AF; color:white; }
QPushButton[configAction="primary"]:disabled { background:%7; color:%4; border:1px dashed %3; }
#conditionApply:disabled, #conditionApplySampling:disabled { background:%7; color:%4; border:1px solid %3; }
#instructionConditionsMode:checked,#instructionRmMode:checked { background:%5; border:1px solid %6; color:%6; font-weight:650; }
QPushButton[configAction="secondary"], QPushButton[configAction="choice"]:checked {
    background:%5; border:1px solid transparent; color:%6; font-weight:600;
}
QPushButton[configAction="secondary"]:disabled, QPushButton[configAction="choice"]:disabled { background:%7; border:1px dashed %3; color:%4; }
QPushButton[configAction="link"] { border:none; background:transparent; color:%6; padding:2px 0; }
QPushButton[configAction="link"]:hover { text-decoration:underline; }
QPushButton[configAction="operator"] { padding:4px 6px; min-width:12px; min-height:22px; }
QWidget[configCode="true"], #conditionPins::item {
    font-family:"JetBrains Mono","DejaVu Sans Mono",Consolas,monospace; font-size:%9px;
}
#expression:focus, #sampling:focus { border:1px solid %6; }
#expression, #sampling, #stimRangeLower, #stimRangeUpper, #stimPercentage { padding:4px 11px; min-height:24px; }
#conditionGenerated { background:%1; border:none; padding:0; }
#constraintPreview { padding:6px 10px; }
#conditionPins { border:none; border-radius:0; padding:0; gridline-color:%3; }
#conditionPins::item { padding:0 11px; background:%2; }
#conditionPins::item:selected { background:%5; }
#workingTable[configTable="instruction"], #workingTable[configTable="stimulus"] {
    background:%2; selection-background-color:%5; border:0; border-radius:0;
    alternate-background-color:%2; outline:0;
}
#conditionPins QHeaderView::section, QTableView[configTable="instruction"] QHeaderView::section,
QTableView[configTable="stimulus"] QHeaderView::section {
    background:%7; color:%4; border:none; border-bottom:1px solid %3; padding:0 10px; min-height:34px; font-weight:600; font-size:%10px;
}
)css").arg(dark?"#0A0F18":"#F3F5F8",dark?"#121B2B":"#FFFFFF",dark?"#1E2C42":"#E2E7F0",
             dark?"#768CAB":"#64748B",dark?"#182B4B":"#EBF2FF",dark?"#3B82F6":"#1D4ED8",
             dark?"#0F1725":"#F7F9FC").arg(font+2).arg(font).arg(font-1)
        .arg(dark?"#2E2411":"#FFFBEB",dark?"#FBBF24":"#B45309",
             dark?"#0D2C26":"#ECFDF5",dark?"#34D399":"#047857",
             dark?"#3B82F6":"#1D4ED8");
}
}
