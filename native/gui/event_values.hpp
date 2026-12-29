#pragma once
#include "sim/event_values.hpp"
#include "third_party/json.hpp"
#include <QWidget>
#include <QString>

class QLabel;
class QPushButton;
class QComboBox;
class QSpinBox;
class QPlainTextEdit;
class QTableView;

namespace svut::desktop {
class BitfieldPanel;
// Scoped, read-only evidence viewer. A caller must provide the selected
// actual E03 Event and clear this panel on task/index replacement. No task
// pointer, reconstructed value or independent audit judgment is retained.
class EventValuePanel final : public QWidget {
public:
    explicit EventValuePanel(QWidget* parent=nullptr);
    void setEvent(const events::Event& event);
    void reset(const QString& reason={});
    void setDecodeContext(const QString& projectRoot,const nlohmann::json& runProof,const QString& expectedRun);
    const event_values::Analysis& analysis() const {return current;}
private:
    class BitModel;
    event_values::Analysis current;
    QString rawEvent;
    QLabel *identity=nullptr,*state=nullptr,*summary=nullptr;
    QPushButton *copy=nullptr,*jump=nullptr,*bitfieldToggle=nullptr;
    BitfieldPanel* bitfields=nullptr;
    QComboBox *formatControl=nullptr,*filter=nullptr;
    QSpinBox *fraction=nullptr,*bit=nullptr;
    QPlainTextEdit *expected=nullptr,*actual=nullptr,*mask=nullptr;
    QTableView* table=nullptr;
    BitModel* model=nullptr;
    bool updating=false;
    void refreshValues();
    void refreshRows();
    void jumpToBit();
    void refreshEnabled();
};
}
