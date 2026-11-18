#pragma once
#include "Scene.h"
#include <QMainWindow>
#include <QLocalServer>
#include <QTreeWidget>
#include <QLineEdit>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QPlainTextEdit>
#include <QCheckBox>
class NifSkope;
namespace offset {
class Editor final:public QObject {
public:
    Editor(NifSkope*,QString root);
    void start();
    QJsonObject execute(const QJsonObject&);
protected:
    bool eventFilter(QObject*,QEvent*)override;
private:
    void createUi();
    void refresh();
    void openItem(QString id);
    void save();
    void changed();
    void remember();
    void failure(const QString&);
    QString projectPath()const;
    QJsonObject eligibleRecord(const QString& id)const;
    QString exportDocument(Document&);
    QJsonObject applyBatch(const QJsonObject&);
    NifSkope* _window;QString _root;Rig _rig;Document _document;SceneAdapter _scene;
    QJsonArray _catalog,_groups;QVector<Document> _undo,_redo;
    QHash<QString,QJsonObject> _records;
    QLocalServer _server;QTreeWidget* _items{};QLineEdit* _search{};QSet<QString> _unlistedApproved,_unlistedInverted;QComboBox* _hand{},*_joint{},*_view{};
    std::array<QDoubleSpinBox*,3> _position{},_angles{},_jointAngles{};
    QDoubleSpinBox* _bend{};QLabel* _status{};QPlainTextEdit* _findings{};
    QCheckBox* _comparison{},*_overlay{},*_bothHands{},*_editing{};
    void setEditing(bool);
    void filterItems();
    void saveLibraryMarks();
    bool _sync{false},_baseline{false},_picking{false};
    int _dragAxis{-1};QPointF _dragMouse;Document _dragStart;
    QVector3D _dragPivot,_dragDirection,_dragRadial;
};
}
