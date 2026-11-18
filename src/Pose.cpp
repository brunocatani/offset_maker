#include "Pose.h"
#include <QFile>
#include <QSaveFile>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <cmath>
#include <algorithm>
#include <stdexcept>
#include <QRegularExpression>

namespace offset {
void require(bool ok,const QString& message){if(!ok)throw std::runtime_error(message.toStdString());}
QMatrix4x4 Frame::matrix()const{QMatrix4x4 m;m.translate(position);m.rotate(rotation);m.scale(scale);return m;}
QVector3D vector3(const QJsonValue& v){auto a=v.toArray();require(a.size()==3,"Expected three components");float p[3];for(int i=0;i<3;++i){require(a[i].isDouble()&&std::isfinite(a[i].toDouble()),"Nonfinite vector");p[i]=float(a[i].toDouble());}return {p[0],p[1],p[2]};}
QJsonArray json(const QVector3D& v){return {v.x(),v.y(),v.z()};}
QJsonArray json(const QQuaternion& q){return {q.x(),q.y(),q.z(),q.scalar()};}
QQuaternion quaternion(const QJsonValue& v){auto a=v.toArray();require(a.size()==4,"Expected quaternion xyzw");for(auto x:a)require(x.isDouble()&&std::isfinite(x.toDouble()),"Nonfinite quaternion");QQuaternion q(float(a[3].toDouble()),float(a[0].toDouble()),float(a[1].toDouble()),float(a[2].toDouble()));require(std::abs(q.length()-1)<.01f,"Quaternion must be normalized");return q.normalized();}
QQuaternion fromNiRows(const QJsonArray& a,int stride){require(a.size()==stride*3,"Expected Ni rotation rows");QMatrix3x3 m;for(int r=0;r<3;++r)for(int c=0;c<3;++c){require(a[r*stride+c].isDouble()&&std::isfinite(a[r*stride+c].toDouble()),"Invalid rotation");m(c,r)=float(a[r*stride+c].toDouble());}for(int r=0;r<3;++r)for(int c=r;c<3;++c){float dot=0;for(int k=0;k<3;++k)dot+=m(k,r)*m(k,c);require(std::abs(dot-(r==c?1.f:0.f))<.005f,"Rotation is not orthonormal");}const float det=m(0,0)*(m(1,1)*m(2,2)-m(1,2)*m(2,1))-m(0,1)*(m(1,0)*m(2,2)-m(1,2)*m(2,0))+m(0,2)*(m(1,0)*m(2,1)-m(1,1)*m(2,0));require(std::abs(det-1)<.005f,"Rotation is reflected or scaled");return QQuaternion::fromRotationMatrix(m).normalized();}
QJsonArray niRows(const QQuaternion& q){auto m=q.toRotationMatrix();QJsonArray a;for(int r=0;r<3;++r)for(int c=0;c<3;++c)a.append(m(c,r));return a;}
QQuaternion slerpExtended(QQuaternion a,QQuaternion b,float t){
    require(std::isfinite(t)&&t>=0&&t<=2,"ROCK scalar must be between 0 and 2");
    a.normalize();b.normalize();float dot=QQuaternion::dotProduct(a,b);if(dot<0){b=-b;dot=-dot;}
    dot=std::clamp(dot,-1.f,1.f);if(dot>.9995f)return (a*(1-t)+b*t).normalized();
    const float angle=std::acos(dot);return (a*(std::sin((1-t)*angle)/std::sin(angle))+b*(std::sin(t*angle)/std::sin(angle))).normalized();
}
QString jointName(int hand,int i){return QString(hand?"LArm_Finger%1%2":"RArm_Finger%1%2").arg(i/3+1).arg(i%3+1);}
void Rig::load(const QString& path){auto root=readJson(path);sourceHash=root["sourceHash"].toString();auto refs=root["bones"].toArray();require(refs.size()==30,"Rig must contain 30 finger bones");for(int h=0;h<2;++h)for(int i=0;i<15;++i){auto& b=bones[h][i];b.name=jointName(h,i);bool found=false;for(auto v:refs){auto r=v.toObject();if(r["name"]!=b.name)continue;require(!found,"Duplicate rig bone");found=true;b.rest=vector3(r["translate"]);b.closed=fromNiRows(r["closed"].toArray(),4);b.open=fromNiRows(r["open"].toArray(),4);}require(found,"Missing rig bone "+b.name);}}
std::array<Frame,15> evaluateJoints(const Rig& rig,const HandPose& pose,int hand){std::array<Frame,15> out;for(int i=0;i<15;++i){out[i].rotation=pose.joints[i];out[i].position=rig.bones[hand][i].rest;if(i%3){const auto& p=out[i-1];out[i].position=p.position+p.rotation.rotatedVector(out[i].position);out[i].rotation=p.rotation*out[i].rotation;}}return out;}
QVector3D proxyOrigin(const Rig& rig,int hand,QVector3D proxyOffset){QVector3D p;for(int f=0;f<5;++f)p+=rig.bones[hand][f*3].rest;p/=6.f;p.setY(-.25f);return p+proxyOffset;}
QJsonObject readJson(const QString& path){QFile f(path);require(f.open(QIODevice::ReadOnly),"Cannot open "+path);require(f.size()<64*1024*1024,"JSON document too large");QJsonParseError e;auto d=QJsonDocument::fromJson(f.readAll(),&e);require(e.error==QJsonParseError::NoError&&d.isObject(),"Invalid JSON: "+path);return d.object();}
void writeJson(const QString& path,const QJsonObject& o){QDir().mkpath(QFileInfo(path).absolutePath());QSaveFile f(path);require(f.open(QIODevice::WriteOnly),"Cannot write "+path);auto b=QJsonDocument(o).toJson();require(f.write(b)==b.size()&&f.commit(),"Atomic save failed: "+path);}
static QJsonObject encodeHand(const HandPose& p){QJsonArray joints,values;for(int i=0;i<15;++i){joints.append(json(p.joints[i]));values.append(p.values[i]);}return {{"present",p.present},{"review",p.review},{"reviewNote",p.reviewNote},{"translate",json(p.object.position)},{"rotation",json(p.object.rotation)},{"scale",p.object.scale},{"joints",joints},{"values",values}};}
static HandPose decodeHand(const QJsonObject& o){HandPose p;p.present=o["present"].toBool();p.review=o["review"].toString(p.present?"imported_unreviewed":"not_started");p.reviewNote=o["reviewNote"].toString();p.object.position=vector3(o["translate"]);p.object.rotation=quaternion(o["rotation"]);p.object.scale=float(o["scale"].toDouble(1));require(std::isfinite(p.object.scale)&&p.object.scale>0,"Invalid object scale");auto j=o["joints"].toArray(),v=o["values"].toArray();require(j.size()==15&&v.size()==15,"Expected 15 joints");for(int i=0;i<15;++i){p.joints[i]=quaternion(j[i]);p.values[i]=float(v[i].toDouble(-1));require(p.values[i]>=0&&p.values[i]<=2,"Scalar outside 0-2");}return p;}
void importOffset(Document& d,const Rig& rig,const QJsonObject& o){
    const int format=o["format"].toInt();require(format>=1&&format<=3,"Unsupported ROCK offset version");auto id=o["object"].toObject();require(id["plugin"].toString().compare(d.plugin,Qt::CaseInsensitive)==0,"Offset plugin differs");bool ok=false;auto fid=id["id"].toString().toUInt(&ok,16);require(ok&&fid==d.id.toUInt(nullptr,16),"Offset object differs");
    for(int h=0;h<2;++h){const QString side=h?"left":"right";if(!o.contains(side))continue;auto entry=o[side].toObject();auto& p=d.hands[h];p.present=true;p.review="imported_unreviewed";p.reviewNote.clear();p.object.position=vector3(entry["translate"]);p.object.rotation=fromNiRows(entry["rotate"].toArray());auto finger=entry["finger"].toObject();auto j=finger["jointValues"].toArray(),v=finger["values"].toArray();for(int i=0;i<15;++i){float value=1;if(j.size()==15)value=float(j[i].toDouble(-1));else if(v.size()==5){value=float(v[i/3].toDouble(-1));const float closed=1-std::min(value,1.f);if(i%3==0)value+=closed*(i/3==0?.15f:.25f);if(i%3==2)value-=closed*(i/3==0?.10f:.15f);value=std::clamp(value,0.f,2.f);}p.values[i]=value;p.joints[i]=slerpExtended(rig.bones[h][i].closed,rig.bones[h][i].open,value);}
        if(entry.contains("exactFinger")){auto exact=entry["exactFinger"].toObject();require(exact["rig"]=="frik-normal-authored-v1","Unsupported exact-pose rig");auto rotations=exact["rotations"].toArray();require(rotations.size()==15,"Expected 15 exact joint rotations");for(int i=0;i<15;++i)p.joints[i]=fromNiRows(rotations[i].toArray());}
    }d.original=o;d.baseline=d.hands;d.review="imported_unreviewed";d.dirty=true;++d.revision;
}
QJsonObject exportOffset(const Document& d,const Rig&){
    QJsonObject o=d.original;o["format"]=3;o["object"]=QJsonObject{{"plugin",d.plugin},{"id","0x"+d.id}};o["objectName"]=d.name;
    // Export only the selected authored hand; retain the other original entry.
    const auto& p=d.hands[d.hand];require(p.present,"Selected hand has no pose");QJsonArray rotations,joints,values;
    for(int i=0;i<15;++i){rotations.append(niRows(p.joints[i]));joints.append(p.values[i]);if(i%3==1)values.append(p.values[i]);}
    o[d.hand?"left":"right"]=QJsonObject{{"translate",json(p.object.position)},{"rotate",niRows(p.object.rotation)},{"finger",QJsonObject{{"values",values},{"jointValues",joints}}},{"exactFinger",QJsonObject{{"rig","frik-normal-authored-v1"},{"rotations",rotations}}}};return o;
}
QJsonObject exportBothHands(const Document& d,const Rig& rig){for(int hand=0;hand<2;++hand){const auto& pose=d.hands[hand];require(pose.present,"Both physical hands must have authored poses");require(pose.review=="offline_reviewed"&&pose.reviewNote.trimmed().size()>=20,"Both hands must complete the six-view review before export");}QJsonObject combined=d.original;combined["format"]=3;combined["object"]=QJsonObject{{"plugin",d.plugin},{"id","0x"+d.id}};combined["objectName"]=d.name;for(int hand=0;hand<2;++hand){Document selected=d;selected.hand=hand;const auto one=exportOffset(selected,rig);combined[hand?"left":"right"]=one[hand?"left":"right"];}return combined;}
QJsonObject encodeProject(const Document& d,const Rig& rig){return {{"format",1},{"plugin",d.plugin},{"id",d.id},{"name",d.name},{"model",d.model},{"assetHash",d.assetHash},{"rigHash",rig.sourceHash},{"hand",d.hand},{"review",d.review},{"original",d.original},{"right",encodeHand(d.hands[0])},{"left",encodeHand(d.hands[1])},{"baselineRight",encodeHand(d.baseline[0])},{"baselineLeft",encodeHand(d.baseline[1])}};}
Document decodeProject(const QJsonObject& o,const Rig& rig){require(o["format"]==1,"Unsupported project format");require(o["rigHash"].toString()==rig.sourceHash,"Rig source changed; review/reimport required");Document d;d.plugin=o["plugin"].toString();d.id=o["id"].toString();d.name=o["name"].toString();require(QRegularExpression("^[A-Za-z0-9_. -]+\\.(esm|esp|esl)$").match(d.plugin).hasMatch()&&QRegularExpression("^[0-9A-Fa-f]{8}$").match(d.id).hasMatch(),"Invalid project object identity");d.model=o["model"].toString();d.assetHash=o["assetHash"].toString();d.hand=o["hand"].toInt();require(d.hand==0||d.hand==1,"Invalid physical hand");d.review=o["review"].toString();d.original=o["original"].toObject();d.hands[0]=decodeHand(o["right"].toObject());d.hands[1]=decodeHand(o["left"].toObject());d.baseline[0]=decodeHand(o["baselineRight"].toObject());d.baseline[1]=decodeHand(o["baselineLeft"].toObject());return d;}
}
