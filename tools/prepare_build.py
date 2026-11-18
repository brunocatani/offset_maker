"""Stage the existing renderer and inject the small application adapter.

No shared dependency is modified. No NIF files are parsed by this script.
"""
import hashlib
import json
import re
import shutil
import sys
from pathlib import Path

source, stage, project, rock, frik_checkout = map(Path, sys.argv[1:])
if not (source / 'NifSkope.pro').is_file():
    raise SystemExit('NifSkope source not found')
if not stage.exists():
    shutil.copytree(source, stage, ignore=shutil.ignore_patterns('.git', '.github', 'debug', 'release', 'bin', 'GeneratedFiles', '*.o'))

def patch(relative, changes):
    text = (source / relative).read_text(encoding='utf-8')
    for old, new in changes:
        if text.count(old) != 1:
            raise SystemExit(f'Native adapter marker changed: {relative}: {old}')
        text = text.replace(old, new)
    target = stage / relative
    if not target.exists() or target.read_text(encoding='utf-8') != text:
        target.write_text(text, encoding='utf-8')

patch('src/glview.h', [
    ('\tQModelIndex indexAt( const QPointF & p, bool shiftModifier = false );',
     '\tQModelIndex indexAt( const QPointF & p, bool shiftModifier = false );\n\tQMatrix4x4 offsetWorldToClip() const;\n\tQImage offsetCaptureFrame();\n\tQVector<QVector3D> offsetMesh(int firstBlock, int lastBlock, bool handOnly = false) const;'),
    ('#include <QOpenGLWindow> // Inherited', '#include <QOpenGLWindow> // Inherited\n#include <QMatrix4x4>\n#include <QVector3D>')])
patch('src/gl/glshape.h', [('\tvirtual void updateLodLevel() { lodTriangleCount = triangles.size(); }',
    '\tvirtual void updateLodLevel() { lodTriangleCount = triangles.size(); }\n\tQVector<Vector3> offsetWorldVertices() const;')])
patch('src/glview.cpp', [('\temit paintUpdate();', '\tglProjection();\n\temit paintUpdate();')])

app = project.as_posix()
pro = (source / 'NifSkope.pro').read_text(encoding='utf-8')
pro += '\nTARGET = OffsetMaker\nSOURCES -= src/main.cpp\n'
pro += 'SOURCES += ' + ' '.join(f'{app}/src/{n}' for n in ['main.cpp','NifRuntime.cpp','Pose.cpp','Scene.cpp','Editor.cpp','NativeView.cpp']) + '\n'
pro += f'HEADERS += {app}/src/Pose.h {app}/src/Scene.h {app}/src/Editor.h\nINCLUDEPATH += {app}/src {(rock / "src").as_posix()} {(rock / "include").as_posix()}\n'
target = stage / 'NifSkope.pro'
if not target.exists() or target.read_text(encoding='utf-8') != pro:
    target.write_text(pro, encoding='utf-8')

# Authored source data is the same authority FRIK uses. No NIF-derived data.
frik = frik_checkout / 'src/skeleton/HandPoseData.cpp'
text = frik.read_text(encoding='utf-8')
pattern = r'HandBonePoseData\{ \.boneName = "([LR]Arm_Finger\d\d)",\s*\.closedRotation = RotationData\{([^}]+)\},\s*\.openRotation = RotationData\{([^}]+)\},\s*\.openTranslation = RE::NiPoint3\(([^)]+)\),\s*\.openTranslationInPowerArmor = RE::NiPoint3\(([^)]+)\)'
def floats(s): return [float(x.strip().rstrip('Ff')) for x in s.split(',') if x.strip()]
bones = [{'name':name,'closed':floats(closed),'open':floats(opened),'translate':floats(pos),'powerArmorTranslate':floats(pa)} for name,closed,opened,pos,pa in re.findall(pattern,text)]
if len(bones) != 30: raise SystemExit('FRIK authored pose source no longer matches 30 bones')
out = project / 'local' / 'frik-rig.json'
out.parent.mkdir(exist_ok=True)
out.write_text(json.dumps({'profile':'frik-normal-authored-v1','source':'FRIK src/skeleton/HandPoseData.cpp','sourceHash':hashlib.sha256(frik.read_bytes()).hexdigest(),'bones':bones},indent=2),encoding='utf-8')
