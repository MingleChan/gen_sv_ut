#pragma once
#include "sim/bitfield.hpp"
#include "third_party/json.hpp"
#include <QWidget>
#include <QByteArray>
#include <functional>
#include <optional>
class QComboBox;
class QCheckBox;
class QLineEdit;
class QPlainTextEdit;
class QLabel;
class QPushButton;
class QTableWidget;
class QFileSystemWatcher;
namespace svut::desktop {
class BitfieldPanel final : public QWidget {
public:
    struct Range {unsigned msb,lsb;QString name;};
    using Highlight=std::function<void(std::optional<Range>,bool jump)>;
    explicit BitfieldPanel(QWidget* parent=nullptr);
    void setHighlight(Highlight callback){highlight=std::move(callback);}
    void setContext(const QString& projectRoot,const nlohmann::json& runProof,const QString& expectedRun);
    void setAnalysis(const event_values::Analysis&);
    void reset();
    void selectBit(unsigned position);
private:
    event_values::Analysis original;
    bitfield::Descriptor descriptor;
    bitfield::Decoded decoded;
    QString root,run;
    nlohmann::json proof;
    QByteArray exactSource;
    QString exactText,sourcePath;
    bool filling=false;
    Highlight highlight;
    QFileSystemWatcher* watch=nullptr;
    QComboBox *mode=nullptr,*projectSource=nullptr,*typeList=nullptr;
    QCheckBox* selectedSpan=nullptr;
    QLineEdit *type=nullptr,*parameters=nullptr;
    QPlainTextEdit *source=nullptr,*exchange=nullptr;
    QLabel *status=nullptr,*scope=nullptr,*selectedValue=nullptr;
    QPushButton *pickProjectSource=nullptr,*discover=nullptr,*apply=nullptr,*exportButton=nullptr,*importButton=nullptr,*openSource=nullptr,*loadDescription=nullptr,*saveDescription=nullptr;
    QTableWidget* fields=nullptr;
    void invalidate(const QString&);
    void openFile(bool description);
    void applyMapping(bool importing);
    void showDecoded();
    void selectField(int row,bool jump);
    void refreshWatch();
    void refreshSources();
    void loadProjectSource();
    void discoverTypes();
    void setSource(const QByteArray&,const QString& path);
    std::string fullSourceBytes()const;
    QString rawSource() const;
    std::string sourceBytes() const;
};
}
