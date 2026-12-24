#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QHash>
#include <QRegularExpression>
#include <QString>
#include <limits>
#include <optional>

namespace svut::desktop {
inline QHash<QString,qint64> parseParamValues(const QJsonObject& dut) {
    QHash<QString,qint64> params;
    const auto arr=dut["params"].toArray();
    params.reserve(arr.size());
    for (const QJsonValue& p:arr) {
        const auto obj=p.toObject();
        const auto name=obj["name"].toString();
        if (name.isEmpty() || params.contains(name)) continue;
        const auto text=obj["text"].toString();
        const auto eq=text.lastIndexOf(u'=');
        if (eq<0) continue;
        const auto rhs=QStringView(text).mid(eq+1).trimmed();
        if (rhs.isEmpty()) continue;
        bool ok=true;
        qint64 val=0;
        for (QChar c:rhs) {
            if (c<u'0' || c>u'9') {ok=false;break;}
            if (val>(std::numeric_limits<qint64>::max()-9)/10) {ok=false;break;}
            val=val*10+(c.unicode()-u'0');
        }
        if (ok) params.insert(name,val);
    }
    return params;
}

inline bool hasScalarKeyword(QStringView s) {
    auto isWord=[](QChar c){
        const auto u=c.unicode();
        return (u>=u'a' && u<=u'z') || (u>=u'A' && u<=u'Z') || (u>=u'0' && u<=u'9') || u==u'_';
    };
    const qsizetype n=s.size();
    for (qsizetype i=0;i<n;) {
        if (!isWord(s[i])) {++i;continue;}
        const qsizetype start=i++;
        while (i<n && isWord(s[i])) ++i;
        const auto w=s.sliced(start,i-start);
        if (w==u"logic" || w==u"wire" || w==u"reg" || w==u"bit") return true;
    }
    return false;
}

// Resolve only simple packed bounds. Leave arbitrary SV expressions to the HDL tools.
inline int packedWidth(QStringView declaration,const QHash<QString,qint64>& params) {
    const auto firstBracket=declaration.indexOf(u'[');
    if (firstBracket<0) return hasScalarKeyword(declaration)?1:0;
    auto isWordChar=[](QChar c){
        const auto u=c.unicode();
        return (u>=u'a' && u<=u'z') || (u>=u'A' && u<=u'Z') || (u>=u'0' && u<=u'9') || u==u'_';
    };
    auto resolve=[&](QStringView raw)->std::optional<qint64>{
        QString compact;
        compact.reserve(raw.size());
        for (QChar c:raw) if (c!=u' ') compact.append(c);
        if (compact.isEmpty()) return {};
        qsizetype split=0;
        while (split<compact.size() && isWordChar(compact[split])) ++split;
        if (split==0) return {};
        const QStringView head=QStringView(compact).left(split);
        qint64 base=0;
        bool ok=false;
        const auto it=params.constFind(head.toString());
        if (it!=params.cend()) {
            base=*it;
            ok=true;
        } else {
            base=head.toLongLong(&ok);
        }
        if (!ok) return {};
        qint64 offset=0;
        if (split<compact.size()) {
            const QChar sign=compact[split];
            if ((sign!=u'+' && sign!=u'-') || split+1>=compact.size()) return {};
            const QStringView tail=QStringView(compact).mid(split+1);
            for (QChar c:tail) if (c<u'0' || c>u'9') return {};
            const qint64 mag=tail.toLongLong(&ok);
            if (!ok) return {};
            offset=(sign==u'-')?-mag:mag;
        }
        return base+offset;
    };
    int width=1;
    int openCount=0;
    int rangeCount=0;
    const qsizetype n=declaration.size();
    for (qsizetype i=firstBracket;i<n;++i) {
        if (declaration[i]!=u'[') continue;
        ++openCount;
        const qsizetype close=declaration.indexOf(u']',i+1);
        if (close<0) return 0;
        const qsizetype colon=declaration.indexOf(u':',i+1);
        if (colon<0 || colon>close) return 0;
        const auto lhs=declaration.sliced(i+1,colon-(i+1));
        const auto rhs=declaration.sliced(colon+1,close-(colon+1));
        if (lhs.indexOf(u'[')>=0 || rhs.indexOf(u'[')>=0) return 0;
        const auto a=resolve(lhs), b=resolve(rhs);
        if (!a || !b) return 0;
        const auto size=qAbs(*a-*b)+1;
        if (width*size>4096) return 0;
        width*=int(size);
        ++rangeCount;
        i=close;
    }
    return rangeCount==openCount?width:0;
}

inline int packedWidth(const QString& declaration,const QJsonObject& dut) {
    if (!declaration.contains(u'[')) return hasScalarKeyword(declaration)?1:0;
    return packedWidth(QStringView(declaration),parseParamValues(dut));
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
    QHash<QString,qint64> params;
    QHash<QString,QString> declarations;
    mutable QHash<QString,int> resolved;
public:
    void reset(const QJsonObject& dut) {
        if (source==dut) return;
        source=dut;
        params=parseParamValues(dut);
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
        const auto bits=it->contains('[')?packedWidth(QStringView(*it),params):1;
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
