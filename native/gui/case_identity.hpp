#pragma once
#include <QJsonObject>
#include <QStringList>

namespace svut::desktop {
// Input is the current disk scan, not the form's claimed identity. A missing,
// null or malformed value is never a registration, and reads cannot insert it.
inline QJsonObject scannedIdentity(const QJsonObject& index,const QString& name) {
    if (name.isEmpty()) return {};
    const auto identity=index.value(name).toObject();
    return identity.value("name").toString()==name?identity:QJsonObject{};
}

inline bool hasScannedRegistration(const QJsonObject& index,const QString& name) {
    if (name.isEmpty()) return false;
    if (!scannedIdentity(index,name).isEmpty()) return true;
    for (auto it=index.constBegin();it!=index.constEnd();++it)
        if (!it.key().isEmpty() && it.key().compare(name,Qt::CaseInsensitive)==0
            && it.value().toObject().value("name").toString()==it.key()) return true;
    return false;
}

inline QStringList scannedRegistrations(const QJsonObject& index) {
    QStringList names;
    for (auto it=index.constBegin();it!=index.constEnd();++it)
        if (!it.key().isEmpty() && it.value().toObject().value("name").toString()==it.key()) names<<it.key();
    return names;
}
}
