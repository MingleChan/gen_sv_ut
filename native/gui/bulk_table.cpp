#include "gui/bulk_table.hpp"
#include <QtWidgets>
#include <algorithm>
#include <climits>
#include <optional>

namespace svut::desktop::bulk {
namespace {
constexpr qsizetype maxClipboard=1<<20;
constexpr qint64 maxCells=1<<20;
struct Rectangle {int top=0,left=0,height=0,width=0;QString error;};
Rectangle rectangle(const QAbstractItemModel& model,QModelIndexList selection,const QModelIndex& current){
    if(selection.isEmpty()&&current.isValid())selection<<current;
    if(selection.isEmpty())return {0,0,0,0,"请先选择一个单元格或矩形区域。"};
    QSet<QPair<int,int>> seen;
    int minRow=INT_MAX,minCol=INT_MAX,maxRow=-1,maxCol=-1;
    for(const auto& idx:selection){
        if(!idx.isValid()||idx.model()!=&model||idx.parent().isValid())
            return {0,0,0,0,"选择已变化；请重新选择。"};
        const auto coord=qMakePair(idx.row(),idx.column());
        if(seen.contains(coord))return {0,0,0,0,"所选行列存在重复目标。"};
        seen.insert(coord);
        minRow=qMin(minRow,idx.row());maxRow=qMax(maxRow,idx.row());
        minCol=qMin(minCol,idx.column());maxCol=qMax(maxCol,idx.column());
    }
    const int rows=maxRow-minRow+1,cols=maxCol-minCol+1;
    if(qint64(rows)*cols!=seen.size())return {0,0,0,0,"请只选择一个连续的矩形区域。"};
    return {minRow,minCol,rows,cols,{}};
}
QString coordinate(int row,int col){return QString("第 %1 行，第 %2 列").arg(row+1).arg(col+1);}
QString asciiTrim(QString value) {
    // Spreadsheet padding can be ordinary spaces. Do not silently turn
    // NBSP/Unicode whitespace inside a token into an accepted declaration.
    qsizetype first=0,last=value.size();
    while(first<last&&value[first]==' ')++first;
    while(last>first&&value[last-1]==' ')--last;
    return value.mid(first,last-first);
}
bool validToken(const QString& value) {
    for(const auto c:value)
        if(c.isSpace()||c.isNull()||c=='='||c=='#'||c.category()==QChar::Other_Control)return false;
    return true;
}
}

Matrix parseTsv(QString clipboard) {
    if(clipboard.size()>maxClipboard||clipboard.contains(QChar::Null)||
       clipboard.contains(QChar::ParagraphSeparator)||clipboard.contains(QChar::LineSeparator))
        return {{},"剪贴板超过 1 MiB 或含非法分隔字符。"};
    clipboard.replace("\r\n","\n");
    if(clipboard.contains('\r'))return {{},"TSV 仅支持 LF 或 CRLF 换行。"};
    // Spreadsheet exporters commonly append exactly one line terminator.
    // Preserve all actual rows/cells, including an empty last field.
    if(clipboard.endsWith('\n'))clipboard.chop(1);
    Matrix result;
    qsizetype cols=-1;
    for(const auto& line:clipboard.split('\n',Qt::KeepEmptyParts)){
        const auto cells=line.split('\t',Qt::KeepEmptyParts);
        if(cols<0)cols=cells.size();
        if(cells.size()!=cols)
            return {{},QString("TSV 第 %1 行列数不一致，整批未修改。").arg(result.rows.size()+1)};
        if(qint64(result.rows.size()+1)*cols>maxCells)return {{},"矩形超过 100 万单元格。"};
        result.rows.push_back(cells);
    }
    return result;
}
Patch planPaste(const QAbstractItemModel& model,const QModelIndexList& selected,
                const QModelIndex& current,const Matrix& matrix){
    if(!matrix.error.isEmpty())return {{},matrix.error};
    if(matrix.rows.isEmpty()||matrix.rows[0].isEmpty())return {{},"空矩形。"};
    const auto box=rectangle(model,selected,current);
    if(!box.error.isEmpty())return {{},box.error};
    const auto rows=matrix.rows.size(),cols=matrix.rows[0].size();
    if(rows>INT_MAX||cols>INT_MAX||qint64(rows)*qint64(cols)>maxCells)
        return {{},"矩形超过 100 万单元格。"};
    if((box.height!=1||box.width!=1)&&(box.height!=rows||box.width!=cols))
        return {{},"选区与粘贴矩形大小不一致；整批未修改。"};
    if(qint64(box.top)+rows>model.rowCount()||qint64(box.left)+cols>model.columnCount())
        return {{},coordinate(box.top,box.left)+"：粘贴超出表格范围。"};
    Patch result;
    for(int r=0;r<rows;++r){
        if(matrix.rows[r].size()!=cols)return {{},coordinate(r,0)+"：TSV 列数不一致。"};
        for(int c=0;c<cols;++c){
            const int targetRow=box.top+r,targetCol=box.left+c;
            const auto idx=model.index(targetRow,targetCol);
            if(!(idx.flags()&Qt::ItemIsEditable))return {{},coordinate(targetRow,targetCol)+"：只读标识、注释或未解析语句，整批未修改。"};
            result.cells.push_back({targetRow,targetCol,matrix.rows[r][c]});
        }
    }
    return result;
}
QString copyRectangle(const QAbstractItemModel& model,const QModelIndexList& selected,const QModelIndex& current,QString& error) {
    const auto box=rectangle(model,selected,current);
    error=box.error;if(!error.isEmpty())return {};
    QStringList lines;
    for(int r=0;r<box.height;++r){
        QStringList values;
        for(int c=0;c<box.width;++c){
            const auto value=model.index(box.top+r,box.left+c).data().toString();
            if(value.contains('\t')||value.contains('\r')||value.contains('\n')){
                error=coordinate(box.top+r,box.left+c)+" 含 TSV 分隔字符；请直接复制原文。";return {};
            }
            values<<value;
        }
        lines<<values.join('\t');
    }
    return lines.join('\n');
}

namespace {
struct Token {qsizetype start=0,length=0,valueStart=0;};
struct Row {
    QString text,why;
    QHash<int,Token> tokens; // actual column, never value order or display sort
    bool writable=false;
};
Row parseLine(QString line,const QStringList& keys) {
    Row row;row.text=std::move(line);
    const auto body=row.text.section('#',0,0);
    static const QRegularExpression token("[^ \\t\\f\\x0b]+");
    auto matches=token.globalMatch(body);
    bool any=false;
    while(matches.hasNext()){
        any=true;
        const auto match=matches.next();const auto word=match.captured();const auto eq=word.indexOf('=');
        int col=-1;
        if(eq>0&&eq+1<word.size()&&word.lastIndexOf('=')==eq){
            const auto key=word.left(eq);
            int i=keys.indexOf(key);
            // The actual S13 compiler also accepts a bare physical pin name.
            if(i<0)i=keys.indexOf("pin."+key);
            if(i>=0)col=i+1;
        }
        if(col<1||row.tokens.contains(col)){
            row.why="包含未识别、重复或非静态的语句；仅原文可编辑。";
            return row;
        }
        row.tokens.insert(col,{match.capturedStart(),match.capturedLength(),eq+1});
    }
    if(!any){row.why="空行或注释；请从文本新增语句。";return row;}
    row.writable=true;return row;
}
QString valueAt(const Row& row,int col){
    auto it=row.tokens.find(col);
    if(it==row.tokens.end())return {};
    const auto& t=it.value();return row.text.mid(t.start+t.valueStart,t.length-t.valueStart);
}
struct Candidate{QString text,error;};
Candidate makeCandidate(const QList<Row>& rows,const QStringList& fields,const QList<Cell>& cells){
    QMap<int,QList<Cell>> byRow;QSet<QPair<int,int>> seen;
    for(const auto& cell:cells){
        const auto key=qMakePair(cell.row,cell.column);
        if(cell.row<0||cell.row>=rows.size()||cell.column<1||cell.column>fields.size()||
           !rows[cell.row].writable||seen.contains(key))
            return {{},coordinate(cell.row,cell.column)+"：重复、越界或只读目标。"};
        seen.insert(key);byRow[cell.row].push_back(cell);
    }
    QStringList text;
    for(int r=0;r<rows.size();++r){
        const auto& original=rows[r];auto line=original.text;
        if(byRow.contains(r)){
            struct Edit{qsizetype start,length;QString value;};
            QList<Edit> edits;QStringList added;qsizetype insertAt=0;
            for(auto it=original.tokens.begin();it!=original.tokens.end();++it)
                insertAt=qMax(insertAt,it.value().start+it.value().length);
            for(const auto& cell:byRow.value(r)){
                const auto value=asciiTrim(cell.value);
                if(!validToken(value))return {{},coordinate(r,cell.column)+"：只接受一个值（不含空白、= 或 #）。"};
                const auto it=original.tokens.find(cell.column);
                if(it!=original.tokens.end()){
                    const auto t=it.value();
                    if(value.isEmpty())edits.push_back({t.start,t.length,{}});
                    else edits.push_back({t.start+t.valueStart,t.length-t.valueStart,value});
                }else if(!value.isEmpty())added<<fields[cell.column-1]+"="+value;
            }
            if(!added.isEmpty())line.insert(insertAt," "+added.join(' '));
            std::sort(edits.begin(),edits.end(),[](const Edit& a,const Edit& b){return a.start>b.start;});
            for(const auto& e:edits)line.replace(e.start,e.length,e.value);
        }
        text<<line;
    }
    auto candidate=text.join('\n');
    if(candidate.toUtf8().size()>maxClipboard)return {{},"整批场景超过 1 MiB。"};
    return {candidate,{}};
}
// The failed field remains unmistakable even when every cell of a large
// rejected rectangle is selected. A dual border works on both selected
// blue and light/dark backgrounds; the footer supplies text/coordinates.
class ErrorCellDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QPersistentModelIndex error;
    void paint(QPainter* painter,const QStyleOptionViewItem& option,const QModelIndex& index) const override {
        QStyledItemDelegate::paint(painter,option,index);
        if(error!=index)return;
        painter->save();painter->setBrush(Qt::NoBrush);
        painter->setPen(QPen(QColor(97,36,0),4));painter->drawRect(option.rect.adjusted(2,2,-2,-2));
        painter->setPen(QPen(QColor(255,207,96),2));painter->drawRect(option.rect.adjusted(2,2,-2,-2));
        painter->restore();
    }
};
class View final : public QTableView {
public:
    using QTableView::QTableView;
    std::function<void()> onPaste,onCopy,onUndo,onRedo;
    bool editing() const{return state()==EditingState;}
private:
    void keyPressEvent(QKeyEvent* event)override{
        const auto run=[&](QKeySequence::StandardKey key,const auto& fn){if(event->matches(key)&&fn){fn();event->accept();return true;}return false;};
        if(run(QKeySequence::Paste,onPaste)||run(QKeySequence::Copy,onCopy)||
           run(QKeySequence::Undo,onUndo)||run(QKeySequence::Redo,onRedo))return;
        QTableView::keyPressEvent(event);
    }
};
}

struct ScenarioTable::Impl {
    struct Model final:QAbstractTableModel {
        QStringList keys;QList<Row> rows;bool writable=true;
        std::function<bool(QList<Cell>)> edit;
        explicit Model(QStringList names,QObject* parent):QAbstractTableModel(parent),keys(std::move(names)){}
        int rowCount(const QModelIndex& parent={})const override{return parent.isValid()?0:rows.size();}
        int columnCount(const QModelIndex& parent={})const override{return parent.isValid()?0:keys.size()+2;}
        QVariant headerData(int section,Qt::Orientation orientation,int role)const override{
            if(orientation!=Qt::Horizontal||role!=Qt::DisplayRole)return QAbstractTableModel::headerData(section,orientation,role);
            if(section==0)return "行号";
            if(section==keys.size()+1)return "原文 / 注释";
            return keys.value(section-1);
        }
        Qt::ItemFlags flags(const QModelIndex& index)const override{
            auto result=QAbstractTableModel::flags(index);
            if(index.isValid()&&writable&&rows[index.row()].writable&&index.column()>0&&index.column()<=keys.size())
                result|=Qt::ItemIsEditable;
            return result;
        }
        QVariant data(const QModelIndex& index,int role)const override{
            if(!index.isValid()||index.row()>=rows.size())return {};
            const auto& row=rows[index.row()];
            const auto col=index.column();
            if(role==Qt::DisplayRole||role==Qt::EditRole){
                if(col==0)return QString::number(index.row()+1);
                if(col==keys.size()+1)return row.text;
                return valueAt(row,col);
            }
            if(role==Qt::TextAlignmentRole&&col==0)return int(Qt::AlignCenter);
            if(role==Qt::ForegroundRole&&!(flags(index)&Qt::ItemIsEditable))
                return QApplication::palette().color(QPalette::Disabled,QPalette::Text);
            if(role==Qt::ToolTipRole){
                if(col==0)return QString("物理源行 %1（冻结，只读）").arg(index.row()+1);
                if(col==keys.size()+1)return row.text;
                return row.writable?"留空省略键，使用 S13 默认值；Ctrl+V 矩形粘贴。":row.why;
            }
            return {};
        }
        bool setData(const QModelIndex& index,const QVariant& value,int role)override{
            if(role!=Qt::EditRole||!(flags(index)&Qt::ItemIsEditable)||!edit)return false;
            return edit({{index.row(),index.column(),value.toString()}});
        }
        void replace(const QString& source){
            QList<Row> parsed;
            for(const auto& line:source.split('\n',Qt::KeepEmptyParts))parsed<<parseLine(line,keys);
            const bool reset=parsed.size()!=rows.size();
            if(reset)beginResetModel();
            rows=std::move(parsed);
            if(reset)endResetModel();
            else if(!rows.isEmpty())emit dataChanged(index(0,0),index(rows.size()-1,columnCount()-1));
        }
        void setWritable(bool next){
            if(writable==next)return;
            writable=next;if(!rows.isEmpty())emit dataChanged(index(0,0),index(rows.size()-1,columnCount()-1));
        }
    };
    Model* model;
    View *grid,*frozen;
    ErrorCellDelegate* errorDelegate;
    QString snapshot;
    Commit commit;Report report;
    bool writable=true;
    Impl(ScenarioTable* owner,QStringList keys,Commit apply,Report issue,std::function<void()> undo,std::function<void()> redo)
        :model(new Model(std::move(keys),owner)),grid(new View(owner)),frozen(new View(owner)),commit(std::move(apply)),report(std::move(issue)){
        auto selection=new QItemSelectionModel(model,owner);
        grid->setObjectName("scenarioBulkGrid");frozen->setObjectName("scenarioBulkFrozen");
        for(auto* view:{frozen,grid}){
            view->setModel(model);view->setSelectionModel(selection);
            view->setSelectionBehavior(QAbstractItemView::SelectItems);
            view->setSelectionMode(QAbstractItemView::ContiguousSelection);
            view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
            view->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
            view->verticalHeader()->hide();view->verticalHeader()->setDefaultSectionSize(28);
            view->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
            view->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
            view->horizontalHeader()->setSectionsMovable(false);
            view->setAlternatingRowColors(true);
            view->setContextMenuPolicy(Qt::CustomContextMenu);
            view->onPaste=[owner]{owner->paste();};view->onCopy=[owner]{owner->copy();};view->onUndo=undo;view->onRedo=redo;
            QObject::connect(view,&QWidget::customContextMenuRequested,owner,[owner,view](QPoint pt){
                QMenu menu(view);auto copy=menu.addAction("复制选区");auto paste=menu.addAction("矩形粘贴");
                auto chosen=menu.exec(view->viewport()->mapToGlobal(pt));
                if(chosen==copy)owner->copy();else if(chosen==paste)owner->paste();
            });
        }
        errorDelegate=new ErrorCellDelegate(grid);
        grid->setItemDelegate(errorDelegate);
        grid->setColumnHidden(0,true);
        for(int c=1;c<model->columnCount();++c){
            frozen->setColumnHidden(c,true);
            grid->setColumnWidth(c,c==model->columnCount()-1?260:120);
        }
        frozen->setColumnWidth(0,64);frozen->setFixedWidth(66);
        frozen->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        frozen->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        frozen->setEditTriggers(QAbstractItemView::NoEditTriggers);
        // Both views share exactly one index/selection model. Reserve the
        // same horizontal scrollbar height in the frozen view so that the
        // final physical rows remain aligned even when scrolled to the end.
        grid->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
        auto frozenColumn=new QVBoxLayout;frozenColumn->setContentsMargins(0,0,0,0);frozenColumn->setSpacing(0);
        frozenColumn->addWidget(frozen,1);
        auto spacer=new QWidget(owner);spacer->setFixedHeight(grid->horizontalScrollBar()->sizeHint().height());frozenColumn->addWidget(spacer);
        auto layout=new QVBoxLayout(owner);layout->setContentsMargins(0,0,0,0);
        auto hint=new QLabel("冻结行号 · 拖选/Shift 矩形 · Ctrl+C/V · 空单元格省略对应键 · 整批校验后一次撤销");
        hint->setWordWrap(true);layout->addWidget(hint);
        auto tables=new QHBoxLayout;tables->setSpacing(0);tables->addLayout(frozenColumn);tables->addWidget(grid,1);layout->addLayout(tables,1);
        QObject::connect(grid->verticalScrollBar(),&QScrollBar::valueChanged,frozen->verticalScrollBar(),&QScrollBar::setValue);
        QObject::connect(frozen->verticalScrollBar(),&QScrollBar::valueChanged,grid->verticalScrollBar(),&QScrollBar::setValue);
        model->edit=[this](QList<Cell> cells){return applyCells(std::move(cells));};
    }
    bool applyCells(QList<Cell> cells){
        if(!writable){report("当前场景不是可写的静态表格；请编辑源文本。");return false;}
        const auto next=makeCandidate(model->rows,model->keys,cells);
        if(!next.error.isEmpty()){report(next.error);return false;}
        // A corrected value may equal the original source. Let the real
        // compiler clear a prior rejection without creating an undo step.
        return commit(snapshot,next.text); // no mutation until actual compiler gate
    }
};
ScenarioTable::ScenarioTable(QStringList keys,Commit commit,Report report,std::function<void()> undo,std::function<void()> redo,QWidget* parent)
    :QWidget(parent),impl(std::make_unique<Impl>(this,std::move(keys),std::move(commit),std::move(report),std::move(undo),std::move(redo))){}
ScenarioTable::~ScenarioTable()=default;
void ScenarioTable::setSource(const QString& text){
    if(impl->snapshot==text&&!impl->model->rows.isEmpty())return;
    impl->snapshot=text;impl->model->replace(text);
}
void ScenarioTable::setWritable(bool writable){impl->writable=writable;impl->model->setWritable(writable);}
void ScenarioTable::paste(){
    if(impl->grid->editing()){impl->report("请先完成当前单元格编辑，再粘贴矩形。");return;}
    if(const auto mime=QApplication::clipboard()->mimeData();!mime||!mime->hasText()){
        impl->report("剪贴板没有 TSV 文本。");return;
    }
    const auto selection=impl->grid->selectionModel();
    const auto patch=planPaste(*impl->model,selection->selectedIndexes(),selection->currentIndex(),parseTsv(QApplication::clipboard()->text()));
    if(!patch.error.isEmpty()){impl->report(patch.error);return;}
    impl->applyCells(patch.cells);
}
void ScenarioTable::copy(){
    if(impl->grid->editing()){impl->report("请先完成当前单元格编辑，再复制矩形。");return;}
    const auto selection=impl->grid->selectionModel();
    QString error;const auto result=copyRectangle(*impl->model,selection->selectedIndexes(),selection->currentIndex(),error);
    if(!error.isEmpty())impl->report(error);
    else QApplication::clipboard()->setText(result);
}
int ScenarioTable::fieldColumn(const QString& field) const {
    const auto column=impl->model->keys.indexOf(field);
    return column<0?-1:int(column)+1;
}
bool ScenarioTable::focusCell(unsigned sourceLine,const QString& field){
    const auto column=fieldColumn(field);
    if(!impl->writable||!impl->grid->isVisible()||!sourceLine||sourceLine>unsigned(impl->model->rowCount())||column<1)return false;
    const auto index=impl->model->index(int(sourceLine)-1,column);
    if(!(index.flags()&Qt::ItemIsEditable))return false;
    // Rollback must not rewrite the selection: users can correct/re-paste
    // the same rectangle, while the failing field is visible and current.
    impl->errorDelegate->error=index;
    impl->grid->viewport()->update();
    impl->grid->selectionModel()->setCurrentIndex(index,QItemSelectionModel::NoUpdate);
    impl->grid->scrollTo(index,QAbstractItemView::PositionAtCenter);
    impl->grid->setFocus(Qt::OtherFocusReason);
    return true;
}
void ScenarioTable::clearError(){
    if(!impl->errorDelegate->error.isValid())return;
    impl->errorDelegate->error=QPersistentModelIndex{};
    impl->grid->viewport()->update();
}
bool ScenarioTable::focused() const{return impl->grid->hasFocus()||impl->frozen->hasFocus()||
    impl->grid->isAncestorOf(QApplication::focusWidget())||impl->frozen->isAncestorOf(QApplication::focusWidget());}
}
