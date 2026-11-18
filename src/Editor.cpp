#include "Editor.h"
#include "nifskope.h"
#include "glview.h"
#include <QDockWidget>
#include <QVBoxLayout>
#include <QFormLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QGroupBox>
#include <QCheckBox>
#include <QMenuBar>
#include <QToolBar>
#include <QLocalSocket>
#include <QJsonDocument>
#include <QTimer>
#include <QFileInfo>
#include <QSaveFile>
#include <QDir>
#include <QMouseEvent>
#include <QCryptographicHash>
#include <QSignalBlocker>
#include <QScrollArea>
#include <QFileDialog>
#include <QStandardPaths>
#include <QCoreApplication>
#include <algorithm>
#include <cmath>

namespace offset {
namespace {
QStringList requiredReviewViews(){return {"palm","back","side","opposite_side","iso","iso_reverse"};}
QString reviewedViewHash(const Document& d,const Rig& rig){const auto side=d.hand?"left":"right";auto hand=encodeProject(d,rig)[side].toObject();hand.remove("review");hand.remove("reviewNote");hand["assetHash"]=d.assetHash;hand["rigHash"]=rig.sourceHash;hand["cameraSet"]=3;return QString::fromLatin1(QCryptographicHash::hash(QJsonDocument(hand).toJson(QJsonDocument::Compact),QCryptographicHash::Sha256).toHex().left(16));}
QString reviewViewPath(const QString& root,const Document& d,const Rig& rig,const QString& view){const auto side=d.hand?"left":"right";return root+"/evidence/"+d.plugin+"_"+d.id+"_"+side+"_"+reviewedViewHash(d,rig)+"_"+view+".png";}
}
Editor::Editor(NifSkope* w,QString root):QObject(w),_window(w),_root(std::move(root)),_scene(w,_root){
    _rig.load(_root+"/local/frik-rig.json");createUi();
    _window->installEventFilter(this);
    _scene.view()->installEventFilter(this);
    connect(_scene.view(),&GLView::paintUpdate,this,[this]{if(!_document.id.isEmpty())_scene.paintOverlay(_document,_rig,_joint->currentIndex());});
    connect(&_server,&QLocalServer::newConnection,this,[this]{
        while(_server.hasPendingConnections()){auto* socket=_server.nextPendingConnection();socket->setParent(this);auto buffer=std::make_shared<QByteArray>();
            connect(socket,&QLocalSocket::readyRead,this,[this,socket,buffer]{
                buffer->append(socket->readAll());if(buffer->size()>4*1024*1024){socket->abort();return;}
                int end;while((end=buffer->indexOf('\n'))>=0){auto bytes=buffer->left(end);buffer->remove(0,end+1);QJsonParseError error;auto request=QJsonDocument::fromJson(bytes,&error);QJsonObject reply;
                    try{require(error.error==QJsonParseError::NoError&&request.isObject(),"Invalid command JSON");reply=execute(request.object());reply["ok"]=true;}catch(const std::exception& e){reply={{"ok",false},{"error",QString::fromUtf8(e.what())},{"revision",double(_document.revision)}};}
                    socket->write(QJsonDocument(reply).toJson(QJsonDocument::Compact)+'\n');socket->flush();
                }
            });connect(socket,&QLocalSocket::disconnected,socket,&QObject::deleteLater);
        }
    });
    require(_server.listen("OffsetMaker.local"),"Another Offset Maker owns the local control pipe");
}
void Editor::createUi(){
    _window->setWindowTitle("Offset Maker — ROCK hand authoring");_window->resize(1640,1000);
    for(auto* dock:_window->findChildren<QDockWidget*>())dock->hide();
    for(auto* bar:_window->findChildren<QToolBar*>())bar->hide();
    _window->menuBar()->hide();
    _window->setStyleSheet("QWidget{font-family:'Segoe UI';font-size:12px;} QDockWidget{font-size:14px;font-weight:600;} QPushButton{padding:8px;} QGroupBox{margin-top:12px;padding-top:10px;} QDoubleSpinBox{min-height:25px;}");
    auto dock=[&](QString title,Qt::DockWidgetArea side){auto* d=new QDockWidget(title,_window);d->setFeatures(QDockWidget::NoDockWidgetFeatures);auto* p=new QWidget(d);if(side==Qt::RightDockWidgetArea){auto* scroll=new QScrollArea(d);scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);scroll->setWidget(p);d->setWidget(scroll);d->setMinimumWidth(380);}else d->setWidget(p);_window->addDockWidget(side,d);return p;};
    // Library columns: OK = approved (local/offset_approvals.json); Inverted = the object sits upside down
    // in both hands, fixed later by a 180-degree flip (local/offset_inverted.json). An unapproved item with
    // no mark needs a new pose. Only work that is left is listed: approved items, family members that
    // already share an approved offset (data/offset-families.json) and records the editor cannot author
    // (weapons, grenades, mines, excluded records) are not rows.
    auto* left=dock("OBJECT LIBRARY",Qt::LeftDockWidgetArea);left->setMinimumWidth(420);auto* ll=new QVBoxLayout(left);_search=new QLineEdit(left);_search->setPlaceholderText("Search name or FormID");ll->addWidget(_search);
    _items=new QTreeWidget(left);_items->setRootIsDecorated(false);_items->setUniformRowHeights(true);_items->setHeaderLabels({"Object","OK","Inverted"});_items->setColumnWidth(0,260);_items->setColumnWidth(1,44);_items->setColumnWidth(2,70);ll->addWidget(_items);
    connect(_search,&QLineEdit::textChanged,this,[this]{filterItems();});
    connect(_items,&QTreeWidget::itemActivated,this,[this](QTreeWidgetItem* item){try{openItem(item->data(0,Qt::UserRole).toString());}catch(const std::exception& e){failure(e.what());}});
    auto* right=dock("HAND & PLACEMENT",Qt::RightDockWidgetArea);right->setMinimumWidth(350);auto* layout=new QVBoxLayout(right);auto* form=new QFormLayout();
    // Editing is an explicit choice: off for every opened item, so a stray drag, wheel turn or
    // keystroke over the placement panel cannot change a saved pose.
    _editing=new QCheckBox("Edit pose (off = view only)",right);layout->addWidget(_editing);connect(_editing,&QCheckBox::toggled,this,[this](bool on){setEditing(on);});
    _hand=new QComboBox(right);_hand->addItems({"Right hand","Left hand"});form->addRow("Physical hand",_hand);
    _view=new QComboBox(right);_view->addItems({"palm","back","side","opposite_side","top","bottom","iso","iso_reverse"});form->addRow("Camera",_view);
    auto* gizmo=new QComboBox(right);gizmo->addItems({"Move object","Rotate object","Rotate selected joint"});form->addRow("Viewport gizmo",gizmo);layout->addLayout(form);
    connect(gizmo,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int mode){_scene.rotateGizmo=mode>0;_scene.jointGizmo=mode==2;_scene.view()->update();});
    connect(_hand,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int h){if(_sync||_document.id.isEmpty())return;remember();_document.hand=h;_document.review=_document.hands[h].review;++_document.revision;_scene.apply(_document,_rig);refresh();});
    connect(_view,&QComboBox::currentTextChanged,this,[this](const QString& v){_scene.camera(v);});
    auto spins=[&](QString title,std::array<QDoubleSpinBox*,3>& fields,float min,float max,float step){auto* group=new QGroupBox(title,right);auto* f=new QFormLayout(group);for(int i=0;i<3;++i){fields[i]=new QDoubleSpinBox(group);fields[i]->setRange(min,max);fields[i]->setDecimals(4);fields[i]->setSingleStep(step);fields[i]->setKeyboardTracking(false);f->addRow(QStringList{"X","Y","Z"}[i],fields[i]);}layout->addWidget(group);};
    spins("OBJECT · PROXY-LOCAL GAME UNITS",_position,-10000,10000,.1f);spins("OBJECT · ROTATION DEGREES",_angles,-360,360,1);
    for(auto* s:_position)connect(s,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this]{if(_sync)return;remember();auto& p=_document.hands[_document.hand];p.object.position={float(_position[0]->value()),float(_position[1]->value()),float(_position[2]->value())};p.present=true;changed();});
    for(auto* s:_angles)connect(s,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this]{if(_sync)return;remember();auto& p=_document.hands[_document.hand];p.object.rotation=QQuaternion::fromEulerAngles(float(_angles[0]->value()),float(_angles[1]->value()),float(_angles[2]->value()));p.present=true;changed();});
    _joint=new QComboBox(right);for(int f=0;f<5;++f)for(int j=0;j<3;++j)_joint->addItem(QStringList{"Thumb","Index","Middle","Ring","Little"}[f]+" / "+QStringList{"proximal","middle","distal"}[j]);layout->addWidget(_joint);
    _bend=new QDoubleSpinBox(right);_bend->setRange(0,2);_bend->setDecimals(4);_bend->setSingleStep(.02);_bend->setKeyboardTracking(false);auto* bf=new QFormLayout();bf->addRow("Bend seed · 1 = open; 2 = limit",_bend);layout->addLayout(bf);
    spins("JOINT · EXACT LOCAL ROTATION",_jointAngles,-360,360,1);
    connect(_joint,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{refresh();});
    connect(_bend,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this](double v){if(_sync)return;remember();int h=_document.hand,j=_joint->currentIndex();auto& p=_document.hands[h];p.values[j]=float(v);p.joints[j]=slerpExtended(_rig.bones[h][j].closed,_rig.bones[h][j].open,float(v));p.present=true;changed();});
    for(auto* s:_jointAngles)connect(s,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this]{if(_sync)return;remember();auto& p=_document.hands[_document.hand];p.joints[_joint->currentIndex()]=QQuaternion::fromEulerAngles(float(_jointAngles[0]->value()),float(_jointAngles[1]->value()),float(_jointAngles[2]->value()));p.present=true;changed();});
    auto button=[&](QString text,const QString& method){auto* b=new QPushButton(text,right);layout->addWidget(b);connect(b,&QPushButton::clicked,this,[this,method]{try{auto reply=execute({{"method",method}});if(method=="evaluate")_findings->setPlainText(QString::fromUtf8(QJsonDocument(reply).toJson()));}catch(const std::exception& e){failure(e.what());}});return b;};
    button("UNDO","undo");button("REDO","redo");button("SAVE PROJECT","save");button("EVALUATE CONTACT","evaluate");button("EXPORT SELECTED HAND","export");
    auto* importButton=new QPushButton("IMPORT EXISTING ROCK OFFSET",right);layout->addWidget(importButton);
    connect(importButton,&QPushButton::clicked,this,[this]{const auto directory=QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)+"/My Games/Fallout4VR/Mods_Config/ROCK/SavedGrabOffsets";auto path=QFileDialog::getOpenFileName(_window,"Import unreviewed starting pose",directory,"ROCK offsets (*.json)");if(path.isEmpty())return;try{execute({{"method","import_offset"},{"params",QJsonObject{{"path",path}}}});}catch(const std::exception& e){failure(e.what());}});
    auto* comparison=_comparison=new QCheckBox("Show imported baseline (unapproved)",right);layout->addWidget(comparison);connect(comparison,&QCheckBox::toggled,this,[this](bool checked){_baseline=checked;_scene.apply(_document,_rig,checked);});
    auto* both=_bothHands=new QCheckBox("Show both hands (other hand at its saved pose)",right);layout->addWidget(both);connect(both,&QCheckBox::toggled,this,[this](bool checked){if(_sync)return;try{execute({{"method","set_both_hands"},{"params",QJsonObject{{"enabled",checked}}}});}catch(const std::exception& e){failure(QString::fromUtf8(e.what()));}});
    auto* overlay=_overlay=new QCheckBox("Show joint and frame overlays",right);overlay->setChecked(true);layout->addWidget(overlay);connect(overlay,&QCheckBox::toggled,this,[this](bool checked){_scene.overlays=checked;_scene.view()->update();});
    for(auto* field:{_position[0],_position[1],_position[2],_angles[0],_angles[1],_angles[2],_jointAngles[0],_jointAngles[1],_jointAngles[2],_bend}){field->setFocusPolicy(Qt::StrongFocus);field->installEventFilter(this);}
    setEditing(false);
    auto* bottom=dock("INSPECTION",Qt::BottomDockWidgetArea);auto* bl=new QVBoxLayout(bottom);_status=new QLabel("Starting",bottom);_status->setWordWrap(true);bl->addWidget(_status);_findings=new QPlainTextEdit(bottom);_findings->setReadOnly(true);_findings->setMaximumHeight(110);bl->addWidget(_findings);
}
void Editor::start(){
    QSet<QString> approved,covered,inverted;
    {QFile file(_root+"/local/offset_approvals.json");if(file.open(QIODevice::ReadOnly))for(const auto& value:QJsonDocument::fromJson(file.readAll()).array())approved.insert(value.toString());}
    {QFile file(_root+"/local/offset_inverted.json");if(file.open(QIODevice::ReadOnly))for(const auto& value:QJsonDocument::fromJson(file.readAll()).array())inverted.insert(value.toString());}
    {QFile file(_root+"/data/offset-families.json");if(file.open(QIODevice::ReadOnly)){const auto members=QJsonDocument::fromJson(file.readAll()).object()["members"].toObject();for(auto it=members.begin();it!=members.end();++it)covered.insert(it.key());}}
    auto catalog=readJson(_root+"/data/vanilla-grab-catalog/catalog.json");auto items=catalog["items"].toArray();_groups=catalog["groups"].toArray();QSet<QString> selected;for(auto group:_groups){auto id=group.toObject()["representative_form_id"].toString();if(!id.isEmpty())selected.insert(id);}
    for(auto item:items){auto row=item.toObject();_records[row["form_id"].toString()]=row;if(!selected.contains(row["form_id"].toString()))continue;_catalog.append(row);
        const auto key=row["plugin"].toString()+"_"+row["form_id"].toString();bool authorable=true;try{eligibleRecord(row["form_id"].toString());}catch(const std::exception&){authorable=false;}
        if(!authorable||approved.contains(key)||covered.contains(key))continue;auto* widget=new QTreeWidgetItem(_items,{row["name"].toString()+" · "+row["form_id"].toString()});
        widget->setData(0,Qt::UserRole,row["form_id"].toString());widget->setData(0,Qt::UserRole+1,key);widget->setFlags(widget->flags()|Qt::ItemIsUserCheckable);
        widget->setCheckState(1,approved.contains(key)?Qt::Checked:Qt::Unchecked);widget->setCheckState(2,inverted.contains(key)?Qt::Checked:Qt::Unchecked);}
    for(int i=0;i<_items->topLevelItemCount();++i){const auto key=_items->topLevelItem(i)->data(0,Qt::UserRole+1).toString();approved.remove(key);inverted.remove(key);}
    _unlistedApproved=approved;_unlistedInverted=inverted;
    // A tick saves at once; the row stays visible until the filter changes, so a misclick can be undone.
    connect(_items,&QTreeWidget::itemChanged,this,[this](QTreeWidgetItem*,int column){if(column>=1)saveLibraryMarks();});
    openItem("001BEAEE");}
void Editor::filterItems(){const auto query=_search->text();for(int i=0;i<_items->topLevelItemCount();++i){auto* item=_items->topLevelItem(i);item->setHidden(!item->text(0).contains(query,Qt::CaseInsensitive));}}
// Marks of items that are not rows (approved earlier, or no longer listed) are written back unchanged.
void Editor::saveLibraryMarks(){QJsonArray approvedOut,invertedOut;for(const auto& key:_unlistedApproved)approvedOut.append(key);for(const auto& key:_unlistedInverted)invertedOut.append(key);
    for(int i=0;i<_items->topLevelItemCount();++i){auto* item=_items->topLevelItem(i);const auto key=item->data(0,Qt::UserRole+1).toString();if(item->checkState(1)==Qt::Checked)approvedOut.append(key);if(item->checkState(2)==Qt::Checked)invertedOut.append(key);}
    const auto write=[this](const QString& path,const QJsonDocument& document){QSaveFile file(path);if(!file.open(QIODevice::WriteOnly)||file.write(document.toJson())<0||!file.commit())failure("Could not save "+path);};
    write(_root+"/local/offset_approvals.json",QJsonDocument(approvedOut));write(_root+"/local/offset_inverted.json",QJsonDocument(invertedOut));}
// A saved profile matches when ROCK's tuning values match; "source" only labels where they were read.
static bool sameTuning(QJsonObject saved,QJsonObject current){saved.remove("source");current.remove("source");return saved==current;}
QString Editor::projectPath()const{return _root+"/workspace/"+_document.plugin+"_"+_document.id+".project.json";}
void Editor::save(){require(!_document.id.isEmpty(),"No document");auto project=encodeProject(_document,_rig);project["tuning"]=_scene.tuning;writeJson(projectPath(),project);_document.dirty=false;refresh();}
QJsonObject Editor::eligibleRecord(const QString& id)const{const QJsonObject record=_records.value(id);require(!record.isEmpty(),"Unknown catalog form ID");require(record["excluded_reasons"].toArray().isEmpty(),"Catalog form is not an eligible carryable item");require(record["record_type"].toString()!="WEAP","Weapon record is outside the authorized object-grip batch");for(auto note:record["notes"].toArray())require(note.toString()!="gun_or_melee_separate_weapon_grip_pipeline","Gun/melee item requires ROCK's separate weapon-grip workflow");return record;}
void Editor::openItem(QString id){if(_document.dirty)save();const QJsonObject record=eligibleRecord(id);
    Document next;next.plugin=record["plugin"].toString();next.id=id;next.name=record["name"].toString();next.model=record["group_model"].toString();for(int h=0;h<2;++h)for(int i=0;i<15;++i){next.hands[h].values[i]=1;next.hands[h].joints[i]=_rig.bones[h][i].open;}next.baseline=next.hands;
    const auto path=_root+"/workspace/"+next.plugin+"_"+id+".project.json";if(QFileInfo::exists(path)){auto saved=readJson(path);require(!saved.contains("tuning")||sameTuning(saved["tuning"].toObject(),_scene.tuning),"ROCK tuning changed; review this authoring profile before reuse");next=decodeProject(saved,_rig);}else{const auto runtimeFolder=QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)+"/My Games/Fallout4VR/Mods_Config/ROCK/SavedGrabOffsets";const auto baselinePath=runtimeFolder+"/"+next.plugin+"_"+id.toUpper()+".json";if(QFileInfo::exists(baselinePath))importOffset(next,_rig,readJson(baselinePath));}
    _scene.load(next,_rig);next.revision=_document.revision+1;_document=std::move(next);_undo.clear();_redo.clear();setEditing(false);refresh();
}
QString Editor::exportDocument(Document& d){const auto path=_root+"/exports/"+d.plugin+"_"+d.id+".json";auto value=exportBothHands(d,_rig);auto check=d;importOffset(check,_rig,value);for(int hand=0;hand<2;++hand)for(int i=0;i<15;++i)require(std::abs(QQuaternion::dotProduct(check.hands[hand].joints[i],d.hands[hand].joints[i]))>.99999f,"Combined export lost an exact joint rotation");writeJson(path,value);return path;}
// Writes generated poses straight into existing projects without loading meshes or rendering.
// Only for poses approved in bulk under a recorded owner approval: every note must start with
// approvalPrefix, and a present hand is replaced only when its own note starts with approvalPrefix
// or one of ownedNotePrefixes, so reviewed, imported and hand-made poses are never touched. Such hands have no six-view evidence;
// the editor renders any of them on demand.
QJsonObject Editor::applyBatch(const QJsonObject& params){
    const auto prefix=params["approvalPrefix"].toString().trimmed();require(prefix.size()>=10,"Batch approval needs the recorded approval prefix");
    // A present hand is replaced only when its note shows the batch owner wrote it (its approved or
    // draft poses); reviewed, imported and hand-made poses carry other notes and are left alone.
    QStringList owned{prefix};for(auto v:params["ownedNotePrefixes"].toArray())if(v.toString().trimmed().size()>=10)owned.append(v.toString().trimmed());
    const auto items=params["items"].toArray();require(!items.isEmpty()&&items.size()<=20000,"Expected 1-20000 batch items");const bool exportReady=params["export"].toBool(true);
    if(_document.dirty)for(auto value:items)require(value.toObject()["id"].toString().compare(_document.id,Qt::CaseInsensitive)!=0,"The open item has unsaved edits and is part of this batch; save or undo them first");
    int applied=0,exported=0;QJsonObject skipped;QSet<QString> touched;
    for(auto value:items){const auto item=value.toObject();const auto id=item["id"].toString().toUpper();const auto side=item["hand"].toString();const auto key=id+"."+side;
        try{require(side=="left"||side=="right","Invalid hand");const int h=side=="left";const auto record=eligibleRecord(id);
            const auto path=_root+"/workspace/"+record["plugin"].toString()+"_"+id+".project.json";require(QFileInfo::exists(path),"No project yet; open the item once so its asset is verified");
            auto saved=readJson(path);require(!saved.contains("tuning")||sameTuning(saved["tuning"].toObject(),_scene.tuning),"ROCK tuning changed; review this authoring profile before reuse");auto d=decodeProject(saved,_rig);
            auto& pose=d.hands[h];require(!pose.present||std::any_of(owned.cbegin(),owned.cend(),[&](const QString& mine){return pose.reviewNote.startsWith(mine);}),"Not written by this batch's owner (reviewed, imported or hand-made); never overwritten");
            const auto note=item["note"].toString().trimmed();require(note.startsWith(prefix)&&note.size()>=20&&note.size()<=512,"Note must start with the approval prefix (20-512 characters)");
            const auto joints=item["joints"].toArray();require(joints.size()==15,"Expected 15 joint rotations");
            pose.object.position=vector3(item["translate"]);pose.object.rotation=quaternion(item["rotation"]).normalized();for(int i=0;i<15;++i)pose.joints[i]=quaternion(joints[i]).normalized();
            pose.present=true;pose.review="offline_reviewed";pose.reviewNote=note;d.review=d.hands[d.hand].review;
            auto project=encodeProject(d,_rig);project["tuning"]=_scene.tuning;writeJson(path,project);++applied;touched.insert(id);
            if(exportReady&&d.hands[1-h].review=="offline_reviewed"&&d.hands[1-h].present){exportDocument(d);++exported;}
        }catch(const std::exception& e){skipped[key]=QString::fromUtf8(e.what());}
    }
    if(touched.contains(_document.id))openItem(_document.id);                // show what the batch wrote
    return {{"applied",applied},{"exported",exported},{"skipped",skipped}};
}
void Editor::remember(){require(!_document.id.isEmpty(),"No object loaded");_undo.append(_document);if(_undo.size()>100)_undo.removeFirst();_redo.clear();}
void Editor::changed(){_document.review="editing";_document.hands[_document.hand].review="editing";_document.hands[_document.hand].reviewNote.clear();_document.dirty=true;++_document.revision;_baseline=false;_scene.apply(_document,_rig);refresh();}
void Editor::refresh(){if(_document.id.isEmpty())return;_sync=true;{QSignalBlocker c(_comparison),o(_overlay),b(_bothHands);_comparison->setChecked(_baseline);_overlay->setChecked(_scene.overlays);_bothHands->setChecked(_scene.bothHands);}_hand->setCurrentIndex(_document.hand);auto& p=_document.hands[_document.hand];auto angles=p.object.rotation.toEulerAngles(),joint=p.joints[_joint->currentIndex()].toEulerAngles();for(int i=0;i<3;++i){_position[i]->setValue(p.object.position[i]);_angles[i]->setValue(angles[i]);_jointAngles[i]->setValue(joint[i]);}_bend->setValue(p.values[_joint->currentIndex()]);_status->setText(QString("%1 · %2 · %3 hand · %4%5").arg(_document.name,_document.id,_document.hand?"left":"right",_document.review,_document.dirty?" · unsaved":""));_sync=false;_scene.view()->update();}
void Editor::failure(const QString& text){_status->setText("ERROR: "+text);_findings->appendPlainText(text);}
QJsonObject Editor::execute(const QJsonObject& request){
    const auto method=request["method"].toString();const auto params=request["params"].toObject();
    if(_baseline&&method!="status"&&method!="get_pose"&&method!="list_items"){_baseline=false;_scene.apply(_document,_rig);refresh();}
    const QSet<QString> reads{"status","list_items","render","evaluate","meshes","get_pose","set_view","set_both_hands","geometry"};
    if(!reads.contains(method)&&request.contains("expectedRevision"))require(request["expectedRevision"].toDouble()==double(_document.revision),"Stale document revision");
    if(method=="status")return {{"item",_document.id},{"name",_document.name},{"hand",_document.hand?"left":"right"},{"revision",double(_document.revision)},{"dirty",_document.dirty},{"review",_document.review},{"reviewNote",_document.hands[_document.hand].reviewNote},{"bothHands",_scene.bothHands},{"pipe","OffsetMaker.local"}};
    if(method=="list_items"){QJsonArray out;const int start=std::max(0,params["offset"].toInt()),count=std::clamp(params["limit"].toInt(50),1,200);for(int i=start;i<_catalog.size()&&i<start+count;++i){auto item=_catalog[i].toObject();QJsonObject review{{"right","not_started"},{"left","not_started"}};const auto path=_root+"/workspace/"+item["plugin"].toString()+"_"+item["form_id"].toString()+".project.json";if(QFileInfo::exists(path)){auto saved=readJson(path);for(auto side:{"right","left"})review[side]=saved[side].toObject()["review"].toString("imported_unreviewed");}item["handReview"]=review;out.append(item);}return {{"total",_catalog.size()},{"items",out}};}
    if(method=="list_group_members"){for(auto g:_groups){auto group=g.toObject();if(group["representative_form_id"]==_document.id){QJsonArray members;for(auto id:group["eligible_member_ids"].toArray())members.append(_records.value(id.toString()));return {{"group",group},{"members",members},{"rule","Equivalent path is only a candidate. Review instance, scale and alternate model notes before approving expansion."}};}}require(false,"No model group");}
    if(method=="open_item")openItem(params["id"].toString());
    else if(method=="select_hand"){const auto side=params["hand"].toString();require(side=="left"||side=="right","Invalid hand");remember();_document.hand=side=="left";_document.review=_document.hands[_document.hand].review;++_document.revision;_scene.apply(_document,_rig);refresh();}
    else if(method=="get_pose")return encodeProject(_document,_rig);
    else if(method=="geometry")return _scene.geometry(_document,_rig);
    else if(method=="import_offset"){auto candidate=_document;importOffset(candidate,_rig,readJson(params["path"].toString()));remember();_document=std::move(candidate);_scene.apply(_document,_rig);save();}
    else if(method=="set_object_pose"){auto frame=_document.hands[_document.hand].object;if(params.contains("translate"))frame.position=vector3(params["translate"]);if(params.contains("rotation"))frame.rotation=quaternion(params["rotation"]);if(params.contains("eulerDegrees")){auto e=vector3(params["eulerDegrees"]);frame.rotation=QQuaternion::fromEulerAngles(e);}remember();auto& p=_document.hands[_document.hand];p.object=frame;p.present=true;changed();}
    else if(method=="set_joints"){auto candidate=_document.hands[_document.hand];auto edits=params["joints"].toArray();require(!edits.isEmpty()&&edits.size()<=15,"Expected 1-15 joint edits");for(auto value:edits){auto e=value.toObject();int i=e["index"].toInt(-1);require(i>=0&&i<15,"Invalid joint index");if(e.contains("scalar")){float v=float(e["scalar"].toDouble(-1));candidate.joints[i]=slerpExtended(_rig.bones[_document.hand][i].closed,_rig.bones[_document.hand][i].open,v);candidate.values[i]=v;}else if(e.contains("rotation"))candidate.joints[i]=quaternion(e["rotation"]);else if(e.contains("eulerDegrees"))candidate.joints[i]=QQuaternion::fromEulerAngles(vector3(e["eulerDegrees"]));else require(false,"Missing joint rotation");}remember();candidate.present=true;_document.hands[_document.hand]=candidate;changed();}
    else if(method=="set_both_hands"){_scene.bothHands=params["enabled"].toBool();if(!_document.id.isEmpty())_scene.apply(_document,_rig);refresh();}
    else if(method=="set_view"){_scene.camera(params["name"].toString("palm"));if(params.contains("overlays"))_scene.overlays=params["overlays"].toBool();refresh();}
    else if(method=="render"){if(params.contains("view"))_scene.camera(params["view"].toString());if(params.contains("zoom"))_scene.zoom(float(params["zoom"].toDouble(1)));const auto view=params["view"].toString("current");const auto path=reviewViewPath(_root,_document,_rig,view);QDir().mkpath(_root+"/evidence");auto img=_scene.capture();require(!img.isNull()&&img.save(path),"Viewport capture failed");return {{"path",path},{"revision",double(_document.revision)},{"poseHash",reviewedViewHash(_document,_rig)},{"view",view},{"width",img.width()},{"height",img.height()}};}
    else if(method=="meshes"){require(!_scene.bothHands,"Hand meshes are reported for one hand; turn off the two-hand view first");_scene.capture();return _scene.meshes();}
    else if(method=="evaluate"){require(!_scene.bothHands,"Contact evaluation measures one hand; turn off the two-hand view first");_scene.capture();return _scene.evaluate(_document,_rig);}
    else if(method=="save")save();
    else if(method=="export"){const auto path=_root+"/exports/"+_document.plugin+"_"+_document.id+".json";auto value=exportOffset(_document,_rig);auto check=_document;importOffset(check,_rig,value);for(int i=0;i<15;++i)require(std::abs(QQuaternion::dotProduct(check.hands[_document.hand].joints[i],_document.hands[_document.hand].joints[i]))>.99999f,"Export lost exact joint rotation");writeJson(path,value);save();return {{"path",path},{"format",3},{"requires","ROCK exact saved-pose format 3 loader"},{"runtimeVerified",false}};}
    else if(method=="apply_batch")return applyBatch(params);
    else if(method=="export_both"){const auto path=exportDocument(_document);save();return {{"path",path},{"format",3},{"requires","ROCK exact saved-pose format 3 loader"},{"runtimeVerified",false}};}
    else if(method=="undo"||method=="redo"){auto& from=method=="undo"?_undo:_redo;auto& to=method=="undo"?_redo:_undo;require(!from.isEmpty(),"Nothing to "+method);auto revision=_document.revision;to.append(_document);_document=from.takeLast();_document.revision=revision;changed();}
    else if(method=="set_review_state"){const auto value=params["state"].toString();require(QSet<QString>{"candidate","offline_reviewed","needs_review"}.contains(value),"This endpoint cannot certify runtime behavior");const auto note=params["note"].toString().trimmed();require(note.size()<=512,"Review note cannot exceed 512 characters");require(value!="offline_reviewed"||note.size()>=20,"Offline review requires a short intended-use/contact note");if(value=="offline_reviewed"){QStringList missing;for(const auto& view:requiredReviewViews()){const auto imagePath=reviewViewPath(_root,_document,_rig,view);if(!QFileInfo(imagePath).isFile())missing.append(view);}require(missing.isEmpty(),"Offline review needs the same hand-pose hash rendered from six views: "+missing.join(", "));}_document.review=value;_document.hands[_document.hand].review=value;_document.hands[_document.hand].reviewNote=note;_document.dirty=true;++_document.revision;save();}
    else if(method=="expand_group"){
        require(_document.hands[_document.hand].review=="offline_reviewed","Only a newly reviewed hand pose can be expanded");
        auto ids=params["approvedEquivalentIds"].toArray();require(!ids.isEmpty()&&ids.size()<=1000,"Provide 1-1000 explicitly reviewed equivalent IDs");QSet<QString> eligible;for(auto g:_groups){auto group=g.toObject();if(group["representative_form_id"]==_document.id)for(auto id:group["eligible_member_ids"].toArray())eligible.insert(id.toString());}
        QSet<QString> unique;for(auto id:ids){const auto value=id.toString();require(eligible.contains(value)&&!unique.contains(value),"Unknown, excluded or duplicate group member");unique.insert(value);const auto row=_records.value(value);require(row["group_model"]==_document.model,"Model identity differs");require(row["template_form_id"].isNull(),"Template-dependent item requires separate authoring");for(auto note:row["notes"].toArray())require(note!="different_male_female_world_models"&&note!="object_template_can_change_instance"&&note!="ammo_has_count_based_3d"&&note!="gun_or_melee_separate_weapon_grip_pipeline","Variant-dependent member requires separate authoring");}
        QJsonArray files;for(auto id:ids){auto clone=_document;clone.id=id.toString();clone.name=_records.value(clone.id)["name"].toString();clone.original={};const auto path=_root+"/exports/expanded/"+clone.plugin+"_"+clone.id+".json";require(!QFileInfo::exists(path),"An expanded export already exists; review it before replacement");writeJson(path,exportOffset(clone,_rig));files.append(path);}return {{"files",files},{"runtimeVerified",false}};
    }
    else require(false,"Unknown method: "+method);
    return {{"revision",double(_document.revision)},{"item",_document.id}};
}
void Editor::setEditing(bool on){{QSignalBlocker block(_editing);_editing->setChecked(on);}for(auto* field:{_position[0],_position[1],_position[2],_angles[0],_angles[1],_angles[2],_jointAngles[0],_jointAngles[1],_jointAngles[2],_bend})field->setEnabled(on);_scene.view()->update();}
bool Editor::eventFilter(QObject* object,QEvent* event){
    // A wheel turn while scrolling the panel must not edit an unfocused number field.
    if(event->type()==QEvent::Wheel&&qobject_cast<QDoubleSpinBox*>(object)&&!static_cast<QWidget*>(object)->hasFocus()){event->ignore();return true;}
    if(object==_window&&event->type()==QEvent::Close){
        try{if(_document.dirty)save();}
        catch(const std::exception& e){failure(e.what());event->ignore();return true;}
    }
    if(object!=_scene.view()||_document.id.isEmpty())return QObject::eventFilter(object,event);
    auto planePoint=[&](QPointF point,QVector3D pivot,QVector3D normal,QVector3D& result){auto inverse=_scene.view()->offsetWorldToClip().inverted();QVector4D a(float(point.x()/_scene.view()->width()*2-1),float(1-point.y()/_scene.view()->height()*2),-1,1),b=a;b.setZ(1);auto origin=(inverse*a).toVector3DAffine();auto direction=((inverse*b).toVector3DAffine()-origin).normalized();float denominator=QVector3D::dotProduct(direction,normal);if(std::abs(denominator)<.00001f)return false;result=origin+direction*(QVector3D::dotProduct(pivot-origin,normal)/denominator);return true;};
    if(event->type()==QEvent::MouseButtonPress){
        auto* mouse=static_cast<QMouseEvent*>(event);if(mouse->button()!=Qt::LeftButton)return false;
        if(mouse->modifiers().testFlag(Qt::ControlModifier)){try{auto hit=_scene.pick(mouse->position());_findings->setPlainText("Picked native object surface (wrist space): "+QString::fromUtf8(QJsonDocument(json(hit)).toJson()));}catch(const std::exception& e){failure(e.what());}_picking=true;return true;}
        if(!_scene.overlays||!_scene.gizmos||!_editing->isChecked())return false;
        auto joints=evaluateJoints(_rig,_document.hands[_document.hand],_document.hand);const auto& hand=_document.hands[_document.hand];int joint=_joint->currentIndex();
        auto pivot=_scene.jointGizmo?joints[joint].position:proxyOrigin(_rig,_document.hand,_scene.proxyOffset)+hand.object.position;
        auto basis=_scene.jointGizmo?joints[joint].rotation:hand.object.rotation;int chosen=-1;float best=12;
        for(int axis=0;axis<3;++axis){QVector3D unit;unit[axis]=1;QVector3D u;u[(axis+1)%3]=1;auto v=QVector3D::crossProduct(unit,u);
            const int count=_scene.rotateGizmo?64:1;for(int i=0;i<count;++i){float angle=i*.09817477f;auto p=_scene.rotateGizmo?pivot+basis.rotatedVector(u*std::cos(angle)+v*std::sin(angle))*3:pivot+basis.rotatedVector(unit)*4;float distance=float(QLineF(mouse->position(),_scene.project(p)).length());if(distance<best){best=distance;chosen=axis;}}
        }
        if(chosen<0)return false;
        QVector3D unit;unit[chosen]=1;_dragDirection=basis.rotatedVector(unit);_dragPivot=pivot;
        if(_scene.rotateGizmo){QVector3D hit;if(!planePoint(mouse->position(),pivot,_dragDirection,hit))return true;_dragRadial=(hit-pivot).normalized();}
        remember();_dragStart=_document;_dragAxis=chosen;_dragMouse=mouse->position();return true;
    }
    if(event->type()==QEvent::MouseMove&&_dragAxis>=0){
        auto* mouse=static_cast<QMouseEvent*>(event);auto& pose=_document.hands[_document.hand];const auto& start=_dragStart.hands[_document.hand];
        if(_scene.rotateGizmo){QVector3D hit;if(planePoint(mouse->position(),_dragPivot,_dragDirection,hit)){auto radial=(hit-_dragPivot).normalized();float angle=std::atan2(QVector3D::dotProduct(_dragDirection,QVector3D::crossProduct(_dragRadial,radial)),QVector3D::dotProduct(_dragRadial,radial))*57.2957795f;QVector3D unit;unit[_dragAxis]=1;auto delta=QQuaternion::fromAxisAndAngle(unit,angle);if(_scene.jointGizmo)pose.joints[_joint->currentIndex()]=(start.joints[_joint->currentIndex()]*delta).normalized();else pose.object.rotation=(start.object.rotation*delta).normalized();}}
        else{auto line=_scene.project(_dragPivot+_dragDirection)-_scene.project(_dragPivot);double length=line.x()*line.x()+line.y()*line.y();if(length>1e-6){auto delta=mouse->position()-_dragMouse;float along=float((delta.x()*line.x()+delta.y()*line.y())/length);pose.object.position=start.object.position+_dragDirection*along;}}
        pose.present=true;changed();return true;
    }
    if(event->type()==QEvent::MouseButtonRelease&&(_dragAxis>=0||_picking)){_dragAxis=-1;_picking=false;return true;}
    if(_dragAxis>=0&&(event->type()==QEvent::FocusOut||(event->type()==QEvent::KeyPress&&static_cast<QKeyEvent*>(event)->key()==Qt::Key_Escape))){auto revision=_document.revision;_document=_dragStart;_document.revision=revision;_dragAxis=-1;if(!_undo.isEmpty())_undo.removeLast();changed();return true;}
    return QObject::eventFilter(object,event);
}
}
