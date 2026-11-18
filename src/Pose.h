#pragma once
#include <QJsonObject>
#include <QJsonArray>
#include <QMatrix4x4>
#include <QQuaternion>
#include <QString>
#include <array>

namespace offset {
struct Frame {
    QVector3D position{};
    QQuaternion rotation{};
    float scale{1};
    QMatrix4x4 matrix() const;
};
struct BoneReference {QString name; QVector3D rest; QQuaternion closed, open;};
struct Rig {
    std::array<std::array<BoneReference,15>,2> bones;
    QString sourceHash;
    void load(const QString& path);
};
struct HandPose {
    bool present{false};
    QString review{"not_started"};
    QString reviewNote;
    Frame object;
    std::array<QQuaternion,15> joints;
    std::array<float,15> values{};
};
struct Document {
    QString plugin, id, name, model, assetHash;
    std::array<HandPose,2> hands, baseline;
    int hand{0};
    quint64 revision{0};
    QString review{"not_started"};
    QJsonObject original;
    bool dirty{false};
};
QQuaternion slerpExtended(QQuaternion a,QQuaternion b,float t);
QQuaternion fromNiRows(const QJsonArray& rows,int stride=3);
QJsonArray niRows(const QQuaternion& q);
QVector3D vector3(const QJsonValue& value);
QJsonArray json(const QVector3D& value);
QJsonArray json(const QQuaternion& value);
QQuaternion quaternion(const QJsonValue& value);
QString jointName(int hand,int joint);
std::array<Frame,15> evaluateJoints(const Rig&,const HandPose&,int hand);
QVector3D proxyOrigin(const Rig&,int hand,QVector3D proxyOffset={.5f,-1.f,0.f});
QJsonObject readJson(const QString& path);
void writeJson(const QString& path,const QJsonObject& value);
void importOffset(Document&,const Rig&,const QJsonObject&);
QJsonObject exportOffset(const Document&,const Rig&);
QJsonObject exportBothHands(const Document&,const Rig&);
QJsonObject encodeProject(const Document&,const Rig&);
Document decodeProject(const QJsonObject&,const Rig&);
void require(bool,const QString&);
}
