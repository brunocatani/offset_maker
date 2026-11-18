// Adapter uses NifSkope's evaluated bone matrices/weights; never decodes NIF data.
#include "glview.h"
#include "gl/glshape.h"
#include "gl/renderer.h"
#include <QMatrix4x4>
#include <QVector3D>
#include <cmath>

QImage GLView::offsetCaptureFrame() {
    // QOpenGLWindow::grabFramebuffer reads the last frame without repainting.
    // Render synchronously on the GUI/context owner so evidence always matches
    // the command's document revision and selected camera.
    makeCurrent();
    paintGL();
    auto image = grabFramebuffer();
    doneCurrent();
    return image;
}

QVector<Vector3> Shape::offsetWorldVertices() const {
    QVector<Vector3> result;result.reserve(verts.size());
    for(qsizetype i=0;i<verts.size();++i){
        Vector3 p=verts[i];
        if(!transformRigid&&size_t(i)<boneWeights0.size()){
            Vector3 sum(0,0,0);float total=0;
            for(int j=0;j<8;++j){
                if(j>=4&&size_t(i)>=boneWeights1.size())break;
                const float encoded=(j<4?boneWeights0[i][j]:boneWeights1[i][j-4]);
                if(!(encoded>0))break;
                const int bone=int(encoded);const float w=encoded-bone;
                if(bone<0||size_t(bone*3+2)>=boneTransforms.size())continue;
                for(int r=0;r<3;++r){const auto& row=boneTransforms[bone*3+r];sum[r]+=w*(row[0]*p[0]+row[1]*p[1]+row[2]*p[2]+row[3]);}total+=w;
            }
            if(total>0)p=sum*(1.f/total);
        }result.append(worldTrans()*p);
    }return result;
}
QVector<QVector3D> GLView::offsetMesh(int first,int last,bool handOnly) const {
    QVector<QVector3D> out;if(!scene||doCompile)return out;
    for(auto* shape:scene->shapes){if(!shape||shape->id()<first||shape->id()>=last||shape->isHidden())continue;
        auto vertices=shape->offsetWorldVertices();
        for(const auto& triangle:shape->triangles){QVector3D p[3];bool valid=true;for(int i=0;i<3;++i){const int index=triangle[i];if(index>=vertices.size()){valid=false;break;}auto v=vertices[index];p[i]={v[0],v[1],v[2]};if(handOnly&&p[i].lengthSquared()>40000)valid=false;}if(valid)for(auto v:p)out.append(v);}
    }return out;
}
QMatrix4x4 GLView::offsetWorldToClip() const {
    QMatrix4x4 projection,viewMatrix;if(!scene||!glContext||!glContext->globalUniforms){projection.fill(0);return projection;}
    for(int r=0;r<4;++r)for(int c=0;c<4;++c)projection(r,c)=glContext->globalUniforms->projectionMatrix[c][r];
    auto origin=scene->view*Vector3(0,0,0);const Vector3 basis[]{scene->view*Vector3(1,0,0)-origin,scene->view*Vector3(0,1,0)-origin,scene->view*Vector3(0,0,1)-origin};
    for(int r=0;r<3;++r){for(int c=0;c<3;++c)viewMatrix(r,c)=basis[c][r];viewMatrix(r,3)=origin[r];}return projection*viewMatrix;
}
