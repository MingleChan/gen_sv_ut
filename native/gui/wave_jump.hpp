#pragma once
#include "sim/wave_jump.hpp"
#include <QWidget>
#include <QString>
#include <memory>
#include <atomic>
#include <map>
class QComboBox;
class QLabel;
class QPushButton;
class QPlainTextEdit;
namespace svut::desktop {
class WaveJumpPanel final:public QWidget {
public:
    explicit WaveJumpPanel(QWidget* parent=nullptr);
    ~WaveJumpPanel()override;
    void bind(std::shared_ptr<const events::Index>,std::uint64_t seq,wave_jump::Context,const QString& originalLog);
    void reset();
    void setActive(bool);
    // Explicit user-local capability, never loaded from the selected project.
    void setProfile(wave_jump::Profile);
private:
    enum class Action{verify,copy,launch};
    QLabel* status=nullptr;
    QComboBox* viewer=nullptr;
    QPlainTextEdit* manual=nullptr;
    QPushButton *launch=nullptr,*verify=nullptr,*copy=nullptr,*profileButton=nullptr,*cancel=nullptr;
    std::map<wave_jump::Viewer,wave_jump::Profile> profiles;
    std::shared_ptr<const events::Index> index;
    std::uint64_t sequence=0;
    wave_jump::Context context;
    QString logPath;
    bool active=false;
    quint64 generation=0;
    std::shared_ptr<std::atomic_bool> token;
    std::optional<wave_jump::Location> current;
    void stop();
    void clearView();
    void state(const QString&,const QString&);
    void start(Action);
    void chooseProfile();
    void pollReceipt(const QString&,std::uint64_t fs,int count,quint64 request,int attempt=0);
};
}
