#include "Scene.h"
#include "nifskope.h"
#include "glview.h"
#include "gamemanager.h"
#include "spells/blocks.h"
#include <QFile>
#include <QCryptographicHash>
#include <QSignalBlocker>
#include <QOpenGLPaintDevice>
#include <QPainter>
#include <QScopeGuard>
#include <QDir>
#include <QSettings>
#include <QStandardPaths>
#include <limits>
#include <cmath>
#include <algorithm>
#include "physics-interaction/hand/HandColliderTypes.h"

namespace offset {
namespace {
// Value adapters instantiate ROCK's dependency-free collider geometry directly.
struct RockPoint {float x{},y{},z{};};
struct RockMatrix {float entry[3][3]{{1,0,0},{0,1,0},{0,0,1}};};
struct RockFrame {RockMatrix rotate;RockPoint translate;float scale{1};};
RockPoint rockPoint(QVector3D p){return {p.x(),p.y(),p.z()};}
QVector3D qtPoint(RockPoint p){return {p.x,p.y,p.z};}
RockFrame rockFrame(const Frame& f){RockFrame result;result.translate=rockPoint(f.position);auto m=f.rotation.toRotationMatrix();for(int r=0;r<3;++r)for(int c=0;c<3;++c)result.rotate.entry[r][c]=m(c,r);return result;}
struct Segment {QString role;QVector3D start,end;float radius{},convex{.1f};};
QVector<Segment> fingerSegments(const Rig& rig,const HandPose& pose,int hand){
    auto joints=evaluateJoints(rig,pose,hand);QVector<Segment> out;
    for(int f=0;f<5;++f)for(int s=0;s<3;++s){
        rock::hand_bone_collider_geometry_math::BoneColliderFrameInput<RockFrame,RockPoint> input;
        input.start=rockFrame(joints[f*3+s]);input.radius=s==0?.55f:s==1?.46f:.38f;input.convexRadius=.1f;
        if(s<2)input.end=rockFrame(joints[f*3+s+1]);else{input.previous=rockFrame(joints[f*3+1]);input.extrapolateFromPrevious=true;input.extrapolateAlongStartBoneAxis=true;}
        const auto frame=rock::hand_bone_collider_geometry_math::buildSegmentColliderFrame(input);require(frame.valid,"ROCK rejected finger collider geometry");
        const auto center=qtPoint(frame.transform.translate),axis=qtPoint(frame.xAxis);
        out.append({jointName(hand,f*3+s),center-axis*(frame.length*.5f),center+axis*(frame.length*.5f),frame.radius,frame.convexRadius});
    }return out;
}
Frame compose(const Frame& a,const Frame& b){return {a.position+a.rotation.rotatedVector(b.position*a.scale),a.rotation*b.rotation,a.scale*b.scale};}
Frame invert(const Frame& f){const auto r=f.rotation.conjugated();return {-r.rotatedVector(f.position)/f.scale,r,1.f/f.scale};}
Frame readFrame(NifModel* m,QModelIndex n){auto p=m->get<Vector3>(n,"Translation");auto q=m->get<Matrix>(n,"Rotation").toQuat();return {{p[0],p[1],p[2]},{q[0],q[1],q[2],q[3]},m->get<float>(n,"Scale")};}
void setFrame(NifModel* m,QModelIndex n,const Frame& f){Matrix r;r.fromQuat(Quat(f.rotation.scalar(),f.rotation.x(),f.rotation.y(),f.rotation.z()));require(m->set<Vector3>(n,"Translation",Vector3(f.position.x(),f.position.y(),f.position.z()))&&m->set<Matrix>(n,"Rotation",r)&&m->set<float>(n,"Scale",f.scale),"Native scene rejected transform");}
QVector3D closestTriangle(QVector3D p,QVector3D a,QVector3D b,QVector3D c){
    auto ab=b-a,ac=c-a,ap=p-a;float d1=QVector3D::dotProduct(ab,ap),d2=QVector3D::dotProduct(ac,ap);if(d1<=0&&d2<=0)return a;
    auto bp=p-b;float d3=QVector3D::dotProduct(ab,bp),d4=QVector3D::dotProduct(ac,bp);if(d3>=0&&d4<=d3)return b;
    float vc=d1*d4-d3*d2;if(vc<=0&&d1>=0&&d3<=0)return a+ab*(d1/(d1-d3));
    auto cp=p-c;float d5=QVector3D::dotProduct(ab,cp),d6=QVector3D::dotProduct(ac,cp);if(d6>=0&&d5<=d6)return c;
    float vb=d5*d2-d1*d6;if(vb<=0&&d2>=0&&d6<=0)return a+ac*(d2/(d2-d6));
    float va=d3*d6-d5*d4;if(va<=0&&(d4-d3)>=0&&(d5-d6)>=0)return b+(c-b)*((d4-d3)/((d4-d3)+(d5-d6)));
    const float denom=va+vb+vc;if(std::abs(denom)<1.e-12f)return a;return a+ab*(vb/denom)+ac*(vc/denom);
}
float rayTriangle(QVector3D o,QVector3D d,QVector3D a,QVector3D b,QVector3D c){auto ab=b-a,ac=c-a,h=QVector3D::crossProduct(d,ac);float det=QVector3D::dotProduct(ab,h);if(std::abs(det)<1e-7f)return -1;float inv=1/det;auto s=o-a;float u=inv*QVector3D::dotProduct(s,h);if(u<0||u>1)return -1;auto q=QVector3D::crossProduct(s,ab);float v=inv*QVector3D::dotProduct(d,q);if(v<0||u+v>1)return -1;float t=inv*QVector3D::dotProduct(ac,q);return t>0?t:-1;}
}
SceneAdapter::SceneAdapter(NifSkope* w,QString p):_window(w),_view(w->getGLView()),_model(new NifModel(w)),_project(std::move(p)){
    _view->setNif(_model);
    const auto config=QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)+"/My Games/Fallout4VR/Mods_Config/ROCK/ROCK_Developer.ini";
    QSettings settings(config,QSettings::IniFormat);settings.beginGroup("PhysicsInteraction");
    for(int hand=0;hand<2;++hand)for(int axis=0;axis<3;++axis){auto key=QString("f%1GrabAuthorityProxyOffset%2GameUnits").arg(hand?"Left":"Right",QStringList{"X","Y","Z"}[axis]);bool ok=false;const auto v=settings.value(key,_proxyOffsets[hand][axis]).toFloat(&ok);require(ok&&std::isfinite(v),"Invalid ROCK proxy configuration: "+key);_proxyOffsets[hand][axis]=v;}
    _pocketDepth=settings.value("fGrabPocketDepthGameUnits",7).toFloat();_pocketRadius=settings.value("fGrabPocketRadiusGameUnits",9).toFloat();
    require(std::isfinite(_pocketDepth)&&_pocketDepth>=0&&std::isfinite(_pocketRadius)&&_pocketRadius>0,"Invalid ROCK pocket configuration");
    const auto radiusOverrides=settings.value("sHandBoneColliderRadiusScaleOverrides","").toString();
    const auto palmOverrides=settings.value("sHandPalmColliderDimensionScaleOverrides","PalmAnchor=0.8,1.0,2.0").toString();
    require(radiusOverrides.isEmpty()&&palmOverrides=="PalmAnchor=0.8,1.0,2.0","This rig profile requires the current default collider dimensions; import a matching calibrated profile before authoring custom dimensions");
    // The label names where the values come from without the machine's Documents path.
    tuning={{"source","Documents/My Games/Fallout4VR/Mods_Config/ROCK/ROCK_Developer.ini"},{"rightProxyOffset",json(_proxyOffsets[0])},{"leftProxyOffset",json(_proxyOffsets[1])},{"pocketDepth",_pocketDepth},{"pocketRadius",_pocketRadius},{"fingerSweepCap",settings.value("fGrabFingerSweepMaxOpenValue",2).toDouble()},{"thumbSweepCap",settings.value("fGrabThumbSweepMaxOpenValue",1.5).toDouble()}};
}
NifModel* SceneAdapter::model()const{return _model;}
void SceneAdapter::load(Document& d,const Rig& rig){
    auto* m=model();require(m,"Renderer not initialized");
    const QString assets=_project+"/local/assets";
    Game::GameManager::close_resources();Game::GameManager::update_folders(Game::FALLOUT_4,{assets,qEnvironmentVariable("FO4VR_DATA_DIR")});Game::GameManager::update_status(Game::FALLOUT_4,true);Game::GameManager::update_other_games_fallback(false);
    const QString objectPath=assets+"/Meshes/"+QString(d.model).replace('\\','/');
    QFile f(objectPath);require(f.open(QIODevice::ReadOnly),"Mesh is not prepared: "+objectPath);
    auto bytes=f.readAll();const auto loadedHash=QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex());
    require(d.assetHash.isEmpty()||d.assetHash==loadedHash,"Object asset changed; reimport and review the pose before reuse");d.assetHash=loadedHash;f.seek(0);
    NifModel incoming;require(incoming.load(f,objectPath.toUtf8().constData()),"Cannot parse native object");auto roots=incoming.getRootLinks();require(roots.size()==1,"Object must have one unambiguous root");
    const auto handPath=assets+"/Meshes/Actors/Character/CharacterAssets/MaleHands.nif";QFile hand(handPath);require(hand.open(QIODevice::ReadOnly)&&m->load(hand,handPath.toUtf8().constData()),"Cannot load prepared native hand mesh");
    _bones.clear();_rest.clear();for(int i=0;i<m->getBlockCount();++i){auto n=m->getBlockIndex(i);if(m->blockInherits(n,"NiNode")){auto name=m->get<QString>(n,"Name");_bones[name]=n;_rest[name]=readFrame(m,n);}}
    for(int h=0;h<2;++h){require(_bones.contains(h?"LArm_Hand":"RArm_Hand"),"Missing wrist");for(int i=0;i<15;++i)require(_bones.contains(jointName(h,i)),"Missing native skin bone "+jointName(h,i));}
    _originalObject=readFrame(&incoming,incoming.getBlockIndex(roots[0]));
    _objectFirst=m->getBlockCount();{const bool held=m->holdUpdates(true);m->setState(BaseModel::Processing);auto restore=qScopeGuard([&]{m->restoreState();m->holdUpdates(held);});auto map=incoming.moveAllNiBlocks(m);require(map.contains(roots[0]),"Native object transfer failed");_object=m->getBlockIndex(map[roots[0]]);blockLink(m,m->getBlockIndex(0),_object);}_objectLast=m->getBlockCount();
    _view->getScene()->options &= ~(Scene::ShowAxes | Scene::ShowGrid | Scene::ShowCollision);
    apply(d,rig);camera("palm");
}
void SceneAdapter::apply(const Document& d,const Rig& rig,bool baseline){
    auto* m=model();require(_object.isValid(),"No loaded object");const auto& pose=(baseline?d.baseline:d.hands)[d.hand];
    proxyOffset=_proxyOffsets[d.hand];
    {QSignalBlocker signalBlocker(m);const bool held=m->holdUpdates(true);auto restore=qScopeGuard([&]{m->holdUpdates(held);});
        Frame object=pose.object;object.position+=proxyOrigin(rig,d.hand,proxyOffset);
        const int other=1-d.hand;const auto& otherPose=(baseline?d.baseline:d.hands)[other];
        // The other hand holds the same object at its own saved pose: its wrist sits at
        // object * inverse(its object frame in its own wrist space).
        Frame otherObject=otherPose.object;otherObject.position+=proxyOrigin(rig,other,_proxyOffsets[other]);
        const bool showOther=bothHands&&otherPose.present;
        const Frame otherWrist=showOther?compose(object,invert(otherObject)):Frame{};
        for(int h=0;h<2;++h){const auto wrist=h?QString("LArm_Hand"):QString("RArm_Hand");auto old=_rest[wrist];const auto inverse=old.matrix().inverted();const bool visible=h==d.hand||showOther;const Frame base=h==d.hand?Frame{}:otherWrist;
            // Both hands share one skinned shape. Translation alone remains visible
            // in an orthographic end-on camera. Collapse all hidden skin bones to
            // one point; visible hands keep their full native transforms.
            for(auto it=_bones.cbegin();it!=_bones.cend();++it){if(!it.key().startsWith(h?"LArm_":"RArm_"))continue;Frame ref=_rest[it.key()];ref.position=visible?inverse.map(ref.position):QVector3D{1000,0,0};ref.rotation=old.rotation.conjugated()*ref.rotation;if(!visible)ref.scale=0;setFrame(m,it.value(),visible?compose(base,ref):ref);}
            if(visible){auto joints=evaluateJoints(rig,h==d.hand?pose:otherPose,h);for(int i=0;i<15;++i)setFrame(m,_bones[jointName(h,i)],compose(base,joints[i]));}
        }
        setFrame(m,_object,object);
    }_view->updateScene();_view->update();
}
void SceneAdapter::camera(const QString& name){_view->setProjection(false);_view->setPosition(-7,1,0);_view->setDistance(23);_view->setZoom(1);if(name=="palm")_view->setRotation(-90,0,0);else if(name=="back")_view->setRotation(90,0,0);else if(name=="side")_view->setRotation(0,90,0);else if(name=="opposite_side")_view->setRotation(0,-90,0);else if(name=="top")_view->setRotation(0,0,0);else if(name=="bottom")_view->setRotation(180,0,0);else if(name=="iso")_view->setRotation(62,0,-28);else if(name=="iso_reverse")_view->setRotation(118,0,152);else require(false,"Unknown view: "+name);_view->update();}
void SceneAdapter::zoom(float factor){require(std::isfinite(factor)&&factor>=.75f&&factor<=4.f,"Viewport zoom must be between 0.75 and 4.0");_view->setZoom(factor);_view->update();}
QImage SceneAdapter::capture(){return _view->offsetCaptureFrame();}
QPointF SceneAdapter::project(QVector3D p)const{auto c=_view->offsetWorldToClip()*QVector4D(p,1);if(std::abs(c.w())<1.e-8)return {-10000,-10000};auto n=c.toVector3DAffine();return {(n.x()+1)*_view->width()/2,(1-n.y())*_view->height()/2};}
QJsonObject SceneAdapter::geometry(const Document& d,const Rig& rig)const{
    auto segments=fingerSegments(rig,d.hands[d.hand],d.hand);QJsonArray result;for(const auto& s:segments)result.append(QJsonObject{{"role",s.role},{"start",json(s.start)},{"end",json(s.end)},{"radius",s.radius},{"convexRadius",s.convex}});
    auto tip=[&](int i){const auto& s=segments[i];return s.end+(s.end-s.start).normalized()*s.convex;};
    const auto proxy=proxyOrigin(rig,d.hand,proxyOffset);
    std::array<RockPoint,5> bases;for(int f=0;f<5;++f)bases[f]=rockPoint(rig.bones[d.hand][f*3].rest);
    const auto palm=rock::hand_bone_collider_geometry_math::buildPalmAnchorFrame(RockFrame{},bases,RockPoint{0,0,1},.75f);
    const float palmLength=std::max(3.f,palm.length*1.15f),radius=1.35f;
    QJsonArray palms;for(int role=0;role<3;++role){const float r=radius*(role==1?.85f:role==2?.95f:1.f);const auto center=proxy-proxyOffset+QVector3D(0,role==1?-.55f:role==2?.75f:0.f,0);const QVector3D dimensions{palmLength*(role==0?.8f:1.f),r*(role==1?.55f:role==2?.70f:.95f),r*2.25f*(role==0?2.f:1.f)};palms.append(QJsonObject{{"role",QStringList{"PalmAnchor","PalmFace","PalmBack"}[role]},{"center",json(center)},{"dimensions",json(dimensions)},{"convexRadius",.1}});}
    return {{"fingerColliders",result},{"palmColliders",palms},{"palmCenter",json(proxy-proxyOffset)},{"grabProxy",json(proxy)},{"pocketCenter",json(proxy+QVector3D(0,-_pocketDepth,0))},{"pocketRadius",_pocketRadius},{"pocketDepth",_pocketDepth},{"thumbTip",json(tip(2))},{"indexTip",json(tip(5))},{"pinchCenter",json((tip(2)+tip(5))*.5f)},{"tuning",tuning},{"assumptions","normal hand, wrist-aligned controller roll; static target geometry, not a Havok trajectory"}};
}
void SceneAdapter::paintOverlay(const Document& d,const Rig& rig,int selected){
    if(!overlays||!_object.isValid())return;
    QOpenGLPaintDevice device(_view->size()*_view->devicePixelRatio());device.setDevicePixelRatio(_view->devicePixelRatio());QPainter painter(&device);painter.setRenderHint(QPainter::Antialiasing);const auto matrix=_view->offsetWorldToClip();
    auto screen=[&](QVector3D p){auto c=matrix*QVector4D(p,1);if(std::abs(c.w())<1.e-8)return QPointF(-10000,-10000);auto n=c.toVector3DAffine();return QPointF((n.x()+1)*_view->width()/2,(1-n.y())*_view->height()/2);};
    auto mark=[&](QVector3D p,QColor color,QString label){auto s=screen(p);painter.setPen(QPen(color,2));painter.drawEllipse(s,4,4);painter.drawText(s+QPointF(8,-7),label);};
    auto joints=evaluateJoints(rig,d.hands[d.hand],d.hand);for(int i=0;i<15;++i){auto p=joints[i].position;auto parent=i%3?joints[i-1].position:QVector3D{};painter.setPen(QPen(i==selected?QColor("#ffbf47"):QColor("#49bdc6"),i==selected?3:1));painter.drawLine(screen(parent),screen(p));if(i==selected)mark(p,QColor("#ffbf47"),jointName(d.hand,i));}
    auto proxy=proxyOrigin(rig,d.hand,proxyOffset);mark({},QColor("#b8bac0"),"Wrist");mark(proxy,QColor("#70e1b0"),"Grab proxy");
    const auto shapes=geometry(d,rig);mark(vector3(shapes["pinchCenter"]),QColor("#ec98cb"),"Pinch pocket");
    painter.setPen(QPen(QColor(80,170,190,125),1,Qt::DashLine));
    for(auto value:shapes["fingerColliders"].toArray()){auto s=value.toObject();auto a=vector3(s["start"]),b=vector3(s["end"]);auto axis=(b-a).normalized();auto radial=QVector3D::crossProduct(axis,{0,1,0}).normalized();if(radial.lengthSquared()<.1f)radial=QVector3D::crossProduct(axis,{0,0,1}).normalized();auto up=QVector3D::crossProduct(axis,radial);float radius=float(s["radius"].toDouble());for(int i=0;i<8;++i){float angle=float(i)*.785398163f;auto offset=(radial*std::cos(angle)+up*std::sin(angle))*radius;painter.drawLine(screen(a+offset),screen(b+offset));}}
    painter.setPen(QPen(QColor(90,225,170,110),1));for(auto value:shapes["palmColliders"].toArray()){auto shape=value.toObject();auto center=vector3(shape["center"]),half=vector3(shape["dimensions"])*.5f;for(int corner=0;corner<8;++corner){QVector3D p;for(int axis=0;axis<3;++axis)p[axis]=center[axis]+((corner&(1<<axis))?half[axis]:-half[axis]);for(int axis=0;axis<3;++axis)if(!(corner&(1<<axis))){auto q=p;q[axis]+=2*half[axis];painter.drawLine(screen(p),screen(q));}}}
    auto pocket=vector3(shapes["pocketCenter"]);painter.setPen(QPen(QColor(112,225,176,80),1,Qt::DashLine));for(int i=0;i<48;++i){float a=i*.130899694f,b=(i+1)*.130899694f;painter.drawLine(screen(pocket+QVector3D(std::cos(a)*_pocketRadius,0,std::sin(a)*_pocketRadius)),screen(pocket+QVector3D(std::cos(b)*_pocketRadius,0,std::sin(b)*_pocketRadius)));}
    if(gizmos){auto pivot=jointGizmo?joints[selected].position:proxy+d.hands[d.hand].object.position;auto basis=jointGizmo?joints[selected].rotation:d.hands[d.hand].object.rotation;const QColor colors[]{QColor("#ee665a"),QColor("#7bd881"),QColor("#68aefa")};for(int axis=0;axis<3;++axis){QVector3D unit;unit[axis]=1;auto direction=basis.rotatedVector(unit);painter.setPen(QPen(colors[axis],3));if(!rotateGizmo&&!jointGizmo){auto end=screen(pivot+direction*4);painter.drawLine(screen(pivot),end);painter.drawEllipse(end,5,5);}else{QVector3D u;u[(axis+1)%3]=1;auto v=QVector3D::crossProduct(unit,u);for(int i=0;i<64;++i){float a=i*.09817477f,b=(i+1)*.09817477f;painter.drawLine(screen(pivot+basis.rotatedVector(u*std::cos(a)+v*std::sin(a))*3),screen(pivot+basis.rotatedVector(u*std::cos(b)+v*std::sin(b))*3));}}}}
    painter.setPen(QColor("#bac6d3"));painter.drawText(14,24,QString("%1 hand  |  revision %2  |  %3").arg(d.hand?"LEFT":"RIGHT").arg(d.revision).arg(d.review));
}
QJsonObject SceneAdapter::meshes()const{QJsonArray object,hand;for(auto p:_view->offsetMesh(_objectFirst,_objectLast))object.append(json(p));for(auto p:_view->offsetMesh(0,_objectFirst,true))hand.append(json(p));return {{"objectTriangles",object},{"handTriangles",hand}};}
QJsonObject SceneAdapter::evaluate(const Document& d,const Rig& rig){
    auto object=_view->offsetMesh(_objectFirst,_objectLast);require(!object.isEmpty(),"Scene has not rendered the current mesh");auto segments=fingerSegments(rig,d.hands[d.hand],d.hand);QJsonArray distances;
    for(int f=0;f<5;++f){const auto& tip=segments[f*3+2];auto point=tip.end+(tip.end-tip.start).normalized()*tip.convex;float distance=std::numeric_limits<float>::max();QVector3D nearest;for(qsizetype i=0;i+2<object.size();i+=3){auto hit=closestTriangle(point,object[i],object[i+1],object[i+2]);float e=(hit-point).length();if(e<distance){distance=e;nearest=hit;}}distances.append(QJsonObject{{"finger",f},{"tipDistanceGameUnits",distance},{"tip",json(point)},{"nearestSurface",json(nearest)}});}
    auto hand=_view->offsetMesh(0,_objectFirst,true);require(object.size()/3<=20000&&hand.size()/3<=20000,"Mesh exceeds interactive evaluation budget");int crossings=0;QJsonArray crossingPoints;
    for(qsizetype h=0;h+2<hand.size();h+=3){for(qsizetype o=0;o+2<object.size();o+=3){bool overlap=true;for(int a=0;a<3;++a){float hmin=std::min({hand[h][a],hand[h+1][a],hand[h+2][a]}),hmax=std::max({hand[h][a],hand[h+1][a],hand[h+2][a]}),omin=std::min({object[o][a],object[o+1][a],object[o+2][a]}),omax=std::max({object[o][a],object[o+1][a],object[o+2][a]});if(hmax<omin||omax<hmin){overlap=false;break;}}if(!overlap)continue;bool intersects=false;QVector3D hit;for(int edge=0;edge<3&&!intersects;++edge){auto start=hand[h+edge],delta=hand[h+(edge+1)%3]-start;float t=rayTriangle(start,delta,object[o],object[o+1],object[o+2]);if(t>1e-5f&&t<.99999f){intersects=true;hit=start+delta*t;}start=object[o+edge];delta=object[o+(edge+1)%3]-start;t=rayTriangle(start,delta,hand[h],hand[h+1],hand[h+2]);if(t>1e-5f&&t<.99999f){intersects=true;hit=start+delta*t;}}if(intersects){++crossings;if(crossingPoints.size()<64)crossingPoints.append(json(hit));}}}
    QJsonArray skinContacts;for(int finger=0;finger<5;++finger){const auto& tip=segments[finger*3+2];float nearest=std::numeric_limits<float>::max();QVector3D surface;int samples=0;for(const auto& vertex:hand){if((vertex-tip.end).lengthSquared()>4)continue;++samples;for(qsizetype i=0;i+2<object.size();i+=3){auto hit=closestTriangle(vertex,object[i],object[i+1],object[i+2]);float distance=(hit-vertex).length();if(distance<nearest){nearest=distance;surface=vertex;}}}skinContacts.append(QJsonObject{{"finger",finger},{"sampledVertices",samples},{"skinGapGameUnits",samples?QJsonValue(nearest):QJsonValue()},{"closestSkinPoint",json(surface)}});}
    return {{"revision",double(d.revision)},{"objectTriangleCount",object.size()/3},{"handTriangleCount",hand.size()/3},{"fingerContacts",distances},{"skinContacts",skinContacts},{"surfaceCrossingPairs",crossings},{"crossingPoints",crossingPoints},{"geometry",geometry(d,rig)},{"penetrationStatus","surface crossings measured; containment of open or disconnected meshes is not certified"},{"runtimeVerified",false}};
}
QVector3D SceneAdapter::pick(QPointF point)const{auto inverse=_view->offsetWorldToClip().inverted();QVector4D a(float(point.x()/_view->width()*2-1),float(1-point.y()/_view->height()*2),-1,1),b=a;b.setZ(1);auto origin=(inverse*a).toVector3DAffine();auto direction=((inverse*b).toVector3DAffine()-origin).normalized();float best=std::numeric_limits<float>::max();auto mesh=_view->offsetMesh(_objectFirst,_objectLast);for(qsizetype i=0;i+2<mesh.size();i+=3){float t=rayTriangle(origin,direction,mesh[i],mesh[i+1],mesh[i+2]);if(t>0&&t<best)best=t;}require(best<std::numeric_limits<float>::max(),"No object surface under pointer");return origin+direction*best;}
}
