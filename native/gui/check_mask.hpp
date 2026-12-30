#pragma once
#include <QStringList>
#include <string_view>

namespace svut::desktop {
// Mask strings are most-significant nibble first. A short mask leaves its
// leading bits untested. Ignore nibble padding beyond the declared port.
inline QStringList missingCheckBits(const QString& name,int width,std::string_view hex) {
    if(width<=0||width>1024||hex.empty()||hex.size()>256)
        return {name+"（掩码范围未知）"};
    QStringList fields;
    int high=-1;
    for(int bit=width-1;bit>=-1;--bit) {
        if(bit>=0){
            const auto offset=static_cast<size_t>(bit/4);
            const char digit=offset<hex.size()?hex[hex.size()-1-offset]:'0';
            const int value=digit>='0'&&digit<='9'?digit-'0':
                digit>='A'&&digit<='F'?digit-'A'+10:digit>='a'&&digit<='f'?digit-'a'+10:-1;
            if(value<0)return {name+"（掩码范围未知）"};
            if(!(value&(1<<(bit%4)))){
                if(high<0)high=bit;
                continue;
            }
        }
        if(high>=0){
            fields<<name+(high==bit+1?QString("[%1]").arg(high):QString("[%1:%2]").arg(high).arg(bit+1));
            high=-1;
        }
    }
    return fields;
}
}
