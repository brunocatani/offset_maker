#include "Pose.h"
#include <QCoreApplication>
#include <QTextStream>
#include <cmath>
using namespace offset;
int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    try{
        Rig rig;rig.load(app.arguments().value(1)+"/local/frik-rig.json");
        for(int h=0;h<2;++h)for(int i=0;i<15;++i){
            const auto& b=rig.bones[h][i];
            require(std::abs(QQuaternion::dotProduct(slerpExtended(b.closed,b.open,0),b.closed))>.99999f,"Closed endpoint drift");
            require(std::abs(QQuaternion::dotProduct(slerpExtended(b.closed,b.open,1),b.open))>.99999f,"Open endpoint drift");
            for(float value:{0.f,1.f,1.6f,1.8f,2.f}){auto q=slerpExtended(b.closed,b.open,value);auto back=fromNiRows(niRows(q));require(std::abs(QQuaternion::dotProduct(q,back))>.99999f,"Ni row conversion drift");}
            require(std::abs(QQuaternion::dotProduct(slerpExtended(b.closed,b.open,1.8f),b.open))<.99999f,"Over-open scalar clamped");
        }
        auto old=readJson(app.arguments().value(1)+"/workspace/baselines/Fallout4.esm_001BEAEE.json");
        Document d;d.plugin="Fallout4.esm";d.id="001BEAEE";d.name="Bottle";
        for(int h=0;h<2;++h)for(int i=0;i<15;++i){d.hands[h].values[i]=1;d.hands[h].joints[i]=rig.bones[h][i].open;}
        importOffset(d,rig,old);require(d.review=="imported_unreviewed","Import approved a bad baseline");
        d.hands[0].joints[7]=(d.hands[0].joints[7]*QQuaternion::fromAxisAndAngle(1,0,0,17)).normalized();
        d.hands[0].values[7]=1.8f;auto exported=exportOffset(d,rig);auto round=d;importOffset(round,rig,exported);
        require(std::abs(QQuaternion::dotProduct(d.hands[0].joints[7],round.hands[0].joints[7]))>.99999f,"Exact edit lost");
        require(round.hands[0].values[7]==1.8f,"Scalar round trip lost range");
        auto decoded=decodeProject(encodeProject(d,rig),rig);require(decoded.id==d.id&&decoded.baseline[0].values[7]==d.baseline[0].values[7],"Project lost baseline");
        auto joints=evaluateJoints(rig,d.hands[0],0);for(int i=0;i<15;++i)if(i%3)require(std::abs((joints[i].position-joints[i-1].position).length()-rig.bones[0][i].rest.length())<.0001f,"Bone length changed");
        bool rejected=false;try{(void)slerpExtended({}, {},2.1f);}catch(...){rejected=true;}require(rejected,"Out-of-domain scalar accepted");
        QTextStream(stdout)<<"PASS: both rigs, scalar 0/1/1.6/1.8/2, Ni rows, exact edit, project baseline, bone lengths\n";
    }catch(const std::exception& e){QTextStream(stderr)<<e.what()<<'\n';return 1;}
}
