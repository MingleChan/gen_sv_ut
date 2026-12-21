#pragma once
#include <QStringList>

namespace svut::desktop {
inline QString actionableProjectWarnings(const QStringList& warnings) {
    QStringList actions;
    for (const auto& warning:warnings) {
        if (warning.startsWith("Accepted disk changes to ")) continue; // already explained in Resolve
        if (warning=="Check the tc_sanity.sv include in dut_pkg.sv")
            actions<<"dut_pkg.sv 中未核实 tc_sanity.sv 的 include。请检查该引用，再运行示例用例。";
        else if (warning.startsWith("Unrecognized SV for "))
            actions<<"无法识别部分现有 SV，已禁用自动替换。请先核对源码与差异。"+QString("\n")+warning;
        else if (!warning.trimmed().isEmpty()) actions<<warning;
    }
    actions.removeDuplicates();
    return actions.join(u'\n');
}
}
