#pragma once
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QSettings>
#include <QVariant>
#include <QObject>
#include <optional>

namespace svut::desktop {
// Preferences are inert UI data, never part of the generated design. Stable
// page/column keys make settings resilient to translated headers and reorders.
class ViewStateStore final : public QObject {
public:
    struct Layout {
        QHash<QString,int> widths;
        QStringList order, hidden;
        QString sort;
        bool descending=false;
        QList<int> sections;
        int inspector=0;
    };
    struct Filter {
        QString query, direction, purpose;
    };
    struct Session {
        QStringList selected;
        QString current, top;
        int vertical=0, horizontal=0;
        bool exists=false, hadRows=false;
    };
    using QObject::QObject;
    static QString rootKey(const QString& path) {
        if (path.isEmpty()) return {};
        const QFileInfo info(path);
        auto canon=info.canonicalFilePath();
        if (canon.isEmpty()) canon=info.absoluteFilePath();
#if defined(Q_OS_WIN)
        canon=canon.toCaseFolded();
#endif
        return QString::fromLatin1(QCryptographicHash::hash(QDir::cleanPath(canon).toUtf8(),
                                                            QCryptographicHash::Sha256).toHex());
    }
    static QString layoutKey(QStringView page,bool narrow) {
        return QString("views/v2/%1/%2").arg(narrow?"narrow":"normal",page.toString());
    }
    QString filterKey(QStringView page,const QString& root) const {
        // This is hot on filter input. Canonicalization of a workspace on NFS
        // can itself block, so resolve each opened root once per session.
        const auto i=rootHashes.constFind(root);
        const auto hash=i!=rootHashes.cend()?i.value():rootHashes.insert(root,rootKey(root)).value();
        return "views/v2/projects/"+hash+"/"+page.toString()+"/filters";
    }
    void stageLayout(QStringView page,bool narrow,const Layout& value) {
        QVariantMap widths;
        for (auto it=value.widths.cbegin();it!=value.widths.cend();++it)
            widths[it.key()]=it.value();
        QVariantList sizes;
        for (const int size:value.sections) sizes<<size;
        pending[layoutKey(page,narrow)]=QVariantMap{
            {"schema",2},{"widths",widths},{"order",value.order},{"hidden",value.hidden},
            {"sort",value.sort},{"descending",value.descending},{"sections",sizes},{"inspector",value.inspector}};
    }
    Layout layout(QStringView page,bool narrow) const {
        const auto map=read(layoutKey(page,narrow)).toMap();
        Layout value;
        if (map.value("schema").toInt()!=2) return value;
        const auto widths=map.value("widths").toMap();
        for (auto it=widths.cbegin();it!=widths.cend();++it) {
            bool ok=false;
            const auto n=it.value().toInt(&ok);
            if (ok && n>=42 && n<=3000) value.widths[it.key()]=n;
        }
        value.order=map.value("order").toStringList();
        value.hidden=map.value("hidden").toStringList();
        value.sort=map.value("sort").toString();
        value.descending=map.value("descending").toBool();
        const auto split=map.value("sections").toList();
        if (split.size()<=8) for (const auto& n:split) {
            const int i=n.toInt();
            if (i<0 || i>10000) {value.sections.clear(); break;}
            value.sections<<i;
        }
        const int size=map.value("inspector").toInt();
        if (size>=0 && size<=1600) value.inspector=size;
        return value;
    }
    void resetLayout(QStringView page,bool narrow) {
        const auto key=layoutKey(page,narrow);
        pending.remove(key);
        QSettings("SVUT","Studio").remove(key);
    }
    void stageFilter(QStringView page,const QString& root,const Filter& filter) {
        const auto k=filterKey(page,root);
        const QVariantMap v{{"query",filter.query},{"direction",filter.direction},{"purpose",filter.purpose}};
        if (root.isEmpty()) sessionFilter[k]=v;
        else pending[k]=v;
    }
    Filter filter(QStringView page,const QString& root) const {
        const auto k=filterKey(page,root);
        const auto m=(root.isEmpty()?QVariant(sessionFilter.value(k)):read(k)).toMap();
        return {m.value("query").toString().left(1024),m.value("direction").toString(),m.value("purpose").toString()};
    }
    void setSession(QStringView page,const Session& state) {session[page.toString()]=state;}
    Session sessionFor(QStringView page) const {return session.value(page.toString());}
    void resetSession() {session.clear();}
    void flush() {
        if (pending.isEmpty()) return;
        QSettings settings("SVUT","Studio");
        for (auto it=pending.cbegin();it!=pending.cend();++it) settings.setValue(it.key(),it.value());
        pending.clear();
        settings.sync();
    }
    static QVariantMap purposes(const QString& root) {
        if (root.isEmpty()) return {};
        return QSettings("SVUT","Studio").value("views/v2/projects/"+rootKey(root)+"/dutPurposes").toMap();
    }
    static void setPurpose(const QString& root,const QString& pin,const QString& purpose) {
        if (root.isEmpty() || pin.isEmpty()) return;
        QSettings settings("SVUT","Studio");
        const auto key="views/v2/projects/"+rootKey(root)+"/dutPurposes";
        auto roles=settings.value(key).toMap();
        if (purpose.isEmpty()) roles.remove(pin);
        else roles[pin]=purpose;
        settings.setValue(key,roles);
    }
private:
    QVariant read(const QString& key) const {
        if (const auto it=pending.constFind(key);it!=pending.cend()) return it.value();
        return QSettings("SVUT","Studio").value(key);
    }
    mutable QHash<QString,QString> rootHashes;
    QHash<QString,QVariant> pending;
    QHash<QString,QVariantMap> sessionFilter;
    QHash<QString,Session> session;
};
}
