#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QHash>
#include <QRegularExpression>
#include <QString>
#include <optional>

namespace svut::desktop {
// Resolve only simple packed bounds. Leave arbitrary SV expressions to the HDL tools.
inline int packedWidth(QString declaration,const QJsonObject& dut) {
    static const QRegularExpression range(R"(\[([^:\]]+):([^\]]+)\])");
    static const QRegularExpression bound(R"(^(\w+)([+-]\d+)?$)");
    static const QRegularExpression value(R"(=\s*(\d+)\s*$)");
    if (!declaration.contains('[')) {
        static const QRegularExpression scalar(R"(\b(?:logic|wire|reg|bit)\b)");
        return declaration.contains(scalar)?1:0;
    }
    auto resolve=[&](QString text)->std::optional<qint64>{
        const auto match=bound.match(text.remove(' '));
        if (!match.hasMatch()) return {};
        auto name=match.captured(1);
        for (QJsonValue p:dut["params"].toArray()) {
            if (p["name"].toString()==name) {
                name=value.match(p["text"].toString()).captured(1);
                break;
            }
        }
        bool ok=false;
        const qint64 base=name.toInt(&ok);
        if (!ok) return {};
        const int offset=match.captured(2).isEmpty()?0:match.captured(2).toInt(&ok);
        if (!ok) return {};
        return base+offset;
    };
    int width=1;
    auto matches=range.globalMatch(declaration);
    int count=0;
    while (matches.hasNext()) {
        auto m=matches.next();
        auto a=resolve(m.captured(1)),b=resolve(m.captured(2));
        if (!a || !b) return 0;
        auto size=qAbs(*a-*b)+1;
        if (width*size>4096) return 0;
        width*=int(size);
        ++count;
    }
    return count==declaration.count('[')?width:0;
}


// Match the Tk helpers: one-bit comparisons use case equality, and decimal
// inputs use a sized literal only if the port width can be resolved.
inline int signalWidth(const QJsonObject& dut,const QString& name) {
    for (QJsonValue port:dut["ports"].toArray()) {
        if (port["name"]!=name) continue;
        const auto declaration=port["text"].toString();
        if (!declaration.contains('[')) return 1;
        return packedWidth(declaration,dut);
    }
    return 0;
}

// A page-local snapshot. Preserve the single-signal helper's first-match
// and scalar semantics without scanning all ports per table cell.
class SignalWidths {
    QJsonObject source;
    QHash<QString,QString> declarations;
    mutable QHash<QString,int> resolved;
public:
    void reset(const QJsonObject& dut) {
        if (source==dut) return;
        source=dut;
        resolved.clear();
        declarations.clear();
        const auto ports=dut["ports"].toArray();
        declarations.reserve(ports.size());
        for (QJsonValue port:ports) {
            const auto name=port["name"].toString();
            if (!declarations.contains(name)) declarations.insert(name,port["text"].toString());
        }
    }
    int width(const QString& name) const {
        const auto cached=resolved.constFind(name);
        if (cached!=resolved.cend()) return *cached;
        const auto it=declarations.constFind(name);
        if (it==declarations.cend()) return 0;
        const auto bits=it->contains('[')?packedWidth(*it,source):1;
        resolved.insert(name,bits);
        return bits;
    }
};

inline QString unsignedDecimalLimit(int width) {
    // Multiply the decimal string in place; values never pass through a
    // machine-sized integer. The largest supported width is 4096 bits.
    QString digits="0";
    for (int bit=0;bit<width;++bit) {
        int carry=1;
        for (int i=digits.size()-1;i>=0;--i) {
            const int n=2*digits.at(i).digitValue()+carry;
            digits[i]=QChar(char16_t(u'0'+n%10));
            carry=n/10;
        }
        if (carry) digits.prepend(u'1');
    }
    return digits;
}

inline std::optional<QString> portValue(QString text,int width) {
    text=text.trimmed();
    if (text.isEmpty() || text.contains(';') || text.contains('\n') || text.contains('\r')) return {};
    static const QRegularExpression decimal("^[0-9]+$");
    if (!decimal.match(text).hasMatch() || width<1) return text;
    int start=0;
    while (start+1<text.size() && text[start]==u'0') ++start;
    text.remove(0,start);
    const auto limit=text.size()<=1 && width>=4?QString("9"):unsignedDecimalLimit(width);
    if (text.size()>limit.size() || (text.size()==limit.size() && text>limit)) return {};
    return QString::number(width)+(width==1?"'b":"'d")+text;
}

inline QString comparePort(const QString& name,int width,const QString& literal) {
    return name+(width==1?" === ":" == ")+literal;
}

struct ValuePreset {QString title,type,value;};
inline QList<ValuePreset> binaryPatterns(int width) {
    QList<ValuePreset> values{{"全 1","fixed","'1"}};
    if (width>1) {
        for (const QString& pair:{QString("10"),QString("01")})
            values.append({"交替 "+pair,"fixed",QString::number(width)+"'b"+pair.repeated((width+1)/2).left(width)});
    }
    return values;
}

inline QList<ValuePreset> stimulusPresets(int width) {
    auto values=binaryPatterns(width);
    if (width==1) {
        for (const int pct:{10,50,90})
            values.append({QString("有效率 %1%").arg(pct),"dist",QString("0:%1, 1:%2").arg(100-pct).arg(pct)});
    } else if (width>1) {
        const int remainder=width%4;
        const auto maximal=(remainder?QString::number((1<<remainder)-1,16):QString())+
            QString(width/4,u'f');
        values.append({"边界值随机","inside","0, 1, "+QString::number(width)+"'h"+maximal});
    }
    return values;
}

inline QList<ValuePreset> casePresets(int width) {
    auto values=binaryPatterns(width);
    if (width==2 || width==3) {
        for (int i=(1<<width)-1;i>=2;--i)
            values.prepend({QString::number(i),"fixed",*portValue(QString::number(i),width)});
    }
    return values;
}
}
