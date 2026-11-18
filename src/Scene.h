#pragma once
#include "Pose.h"
#include <QPersistentModelIndex>
#include <QHash>
#include <QImage>
#include <QObject>
class GLView;
class NifModel;
class NifSkope;
namespace offset {
class SceneAdapter {
public:
    SceneAdapter(NifSkope*,QString project);
    void load(Document&,const Rig&);
    void apply(const Document&,const Rig&,bool baseline=false);
    void camera(const QString& name);
    void zoom(float factor);
    void paintOverlay(const Document&,const Rig&,int selectedJoint);
    QJsonObject evaluate(const Document&,const Rig&);
    QJsonObject meshes() const;
    QImage capture();
    QVector3D pick(QPointF point) const;
    QPointF project(QVector3D point) const;
    QJsonObject geometry(const Document&,const Rig&) const;
    GLView* view()const{return _view;}
    bool overlays{true};
    // Two-hand view: the other hand is shown holding the same object at its own saved pose.
    bool bothHands{false};
    bool gizmos{true};
    bool rotateGizmo{false};
    bool jointGizmo{false};
    QVector3D proxyOffset{.5f,-1.f,0.f};
    QJsonObject tuning;
private:
    NifModel* model()const;
    NifSkope* _window;GLView* _view;NifModel* _model;QString _project;
    int _objectFirst{},_objectLast{};
    QPersistentModelIndex _object;
    Frame _originalObject;
    QHash<QString,QPersistentModelIndex> _bones;
    QHash<QString,Frame> _rest;
    std::array<QVector3D,2> _proxyOffsets{{{.5f,-1.f,0.f},{.5f,-1.f,0.f}}};
    float _pocketDepth{7},_pocketRadius{9};
};
}
