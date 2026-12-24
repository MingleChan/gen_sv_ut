#pragma once
#include "gui/quick_values.hpp"
#include <algorithm>
#include <utility>
#include <utility>
#include <stdexcept>

namespace svut::desktop::stimulus {
inline QString canonical(QString s) {
    s=s.trimmed();
    static const QRegularExpression num("^[0-9]+$");
    if (s.size()>1250 || !num.match(s).hasMatch()) throw std::runtime_error("请输入非负十进制整数");
    int n=0;
    while (n+1<s.size() && s.at(n)=='0') ++n;
    return s.mid(n);
}
inline int cmp(const QString& a,const QString& b) {
    if (a.size()!=b.size()) return a.size()<b.size()?-1:1;
    return a.compare(b);
}
inline QString greaterByOne(QString s) {
    for (int i=s.size()-1;i>=0;--i) {
        if (s.at(i)!='9') {s[i]=QChar(char16_t(s.at(i).unicode()+1));return s;}
        s[i]='0';
    }
    return "1"+s;
}
inline QString lessByOne(QString s) {
    for (int i=s.size()-1;i>=0;--i) {
        if (s.at(i)!='0') {s[i]=QChar(char16_t(s.at(i).unicode()-1));return canonical(s);}
        s[i]='9';
    }
    throw std::runtime_error("无符号数不能减到 0 以下");
}
inline int presetWidth(const QJsonObject& dut,const QString& name) {
    for (const QJsonValue port:dut["ports"].toArray()) {
        if (port["name"]!=name) continue;
        const auto declaration=port["text"].toString();
        // Advanced signed/multi-dimensional types require a verified HDL
        // interpretation. Do not reinterpret an ambiguous SV declaration.
        static const QRegularExpression signedWords(R"(\b(signed|int|integer|byte|shortint|longint|time)\b)");
        if (declaration.contains(signedWords) || declaration.count('[')>1 ||
            !declaration.endsWith(name) || declaration.isEmpty()) return 0;
        return packedWidth(declaration,dut);
    }
    return 0;
}
inline QString parseInteger(QString input) {
    const auto text=input.trimmed().remove('_');
    static const QRegularExpression decimal(R"(^(?:\d+)?'[dD]([0-9]+)$)");
    static const QRegularExpression based(R"(^(?:\d+)?'([hHbBoO])([0-9a-fA-F]+)$)");
    if (const auto d=decimal.match(text);d.hasMatch()) return canonical(d.captured(1));
    if (const auto x=based.match(text);x.hasMatch()) {
        if (x.captured(2).size()>4096) throw std::runtime_error("字面量过长");
        const char kind=x.captured(1).toLower().front().toLatin1();
        const int base=kind=='h'?16:kind=='o'?8:2;
        QString result="0";
        for (const auto ch:x.captured(2).toLower()) {
            int carry=ch.isDigit()?ch.digitValue():ch.unicode()-'a'+10;
            if (carry>=base) throw std::runtime_error("无效进制字面量");
            for (int i=result.size()-1;i>=0;--i) {
                const int next=result.at(i).digitValue()*base+carry;
                result[i]=QChar(char16_t(next%10+'0'));
                carry=next/10;
            }
            if (carry) result.prepend(QString::number(carry));
            if (result.size()>1250) throw std::runtime_error("字面量过长");
        }
        return result;
    }
    static const QRegularExpression underscored("^[0-9][0-9_]*$");
    if (input.contains('_') && !underscored.match(input.trimmed()).hasMatch())
        throw std::runtime_error("无法解析已有约束");
    return canonical(text);
}
struct Range {
    QString lo,hi;
    bool operator==(const Range&) const=default;
};
inline Range checked(const QString& lo,const QString& hi,const QString& max) {
    auto a=parseInteger(lo), b=parseInteger(hi);
    if (cmp(a,b)>0 || cmp(b,max)>0) throw std::runtime_error("范围无效或超出信号位宽");
    return {std::move(a),std::move(b)};
}
inline QString unwrap(QString v) {
    v=v.trimmed();
    if (v.startsWith('(') && v.endsWith(')')) v=v.mid(1,v.size()-2).trimmed();
    if (v.startsWith('{') && v.endsWith('}')) v=v.mid(1,v.size()-2).trimmed();
    return v;
}
inline Range parseRange(const QString& text,const QString& max) {
    auto raw=text.trimmed();
    if (raw.startsWith('[') && raw.endsWith(']')) {
        const auto parts=raw.mid(1,raw.size()-2).split(':');
        if (parts.size()!=2) throw std::runtime_error("无效闭区间");
        return checked(parts.first(),parts.last(),max);
    }
    return checked(raw,raw,max);
}
inline QString joinRanges(QList<Range> all) {
    std::sort(all.begin(),all.end(),[](const Range& a,const Range& b){return cmp(a.lo,b.lo)<0;});
    QList<Range> merged;
    for (const auto& r:all) {
        if (merged.isEmpty() || cmp(r.lo,greaterByOne(merged.last().hi))>0) merged<<r;
        else if (cmp(r.hi,merged.last().hi)>0) merged.last().hi=r.hi;
    }
    QStringList out;
    for (const auto& r:merged) out<<(r.lo==r.hi?r.lo:"["+r.lo+":"+r.hi+"]");
    return out.join(", ");
}
inline QString range(int width,const QString& lo,const QString& hi,const QString& previous={}) {
    if (width<1 || width>4096) throw std::runtime_error("仅支持已知的无符号位宽");
    const auto max=unsignedDecimalLimit(width);
    QList<Range> all{checked(canonical(lo),canonical(hi),max)};
    if (!previous.isEmpty())
        for (const auto& v:unwrap(previous).split(',')) all<<parseRange(v,max);
    return joinRanges(all);
}
inline QString validateInside(int width,const QString& expression) {
    if (width<1 || width>4096) throw std::runtime_error("仅支持已知的无符号位宽");
    const auto max=unsignedDecimalLimit(width);
    QList<Range> all;
    for (const auto& v:unwrap(expression).split(',')) all<<parseRange(v,max);
    return joinRanges(all);
}
struct Weight { Range range; QString value; };
inline QString weights(int width,const QString& expression,const QString& previous={}) {
    if (width<1 || width>4096) throw std::runtime_error("仅支持明确的位宽");
    const auto max=unsignedDecimalLimit(width);
    QList<Weight> pairs;
    auto read=[&](const QString& source,bool append) {
        for (auto value:unwrap(source).split(',')) {
            const auto at=value.lastIndexOf(':');
            if (at<1) throw std::runtime_error("分布应为 值:权重 或 [下限:上限]:权重");
            const auto bounds=parseRange(value.left(at),max);
            const auto weight=canonical(value.mid(at+1));
            bool duplicate=false;
            for (const auto& existing:pairs) {
                if (cmp(existing.range.hi,bounds.lo)<0||cmp(existing.range.lo,bounds.hi)>0) continue;
                if (append && existing.range==bounds && existing.value==weight) {duplicate=true;break;}
                throw std::runtime_error("范围重复或重叠；请改权重或显式替换");
            }
            if (!duplicate) pairs<<Weight{bounds,weight};
        }
    };
    if (!previous.isEmpty()) read(previous,false);
    read(expression,!previous.isEmpty());
    if (std::none_of(pairs.begin(),pairs.end(),[](const Weight& w){return w.value!="0";}))
        throw std::runtime_error("总权重必须大于 0");
    QStringList out;
    for (const auto& p:pairs)
        out<<(p.range.lo==p.range.hi?p.range.lo:"["+p.range.lo+":"+p.range.hi+"]")+":"+p.value;
    return out.join(", ");
}
inline ValuePreset probability(int percentage) {
    if (percentage<0 || percentage>100) throw std::runtime_error("概率应为 0 至 100 的整数");
    if (percentage==0 || percentage==100) return {{}, "fixed",percentage==0?"1'b0":"1'b1"};
    return {{},"dist",QString("0:%1, 1:%2").arg(100-percentage).arg(percentage)};
}
}
