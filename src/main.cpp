#include "Editor.h"
#include "nifskope.h"
#include "model/nifmodel.h"
#include "model/kfmmodel.h"
#include "gamemanager.h"
#include <QApplication>
#include <QSettings>
#include <QDir>
#include <QFile>
#include <QTextStream>
#include <QTimer>
#include <QSurfaceFormat>
#include <QCommandLineParser>
#include <QColorSpace>

int main(int argc,char** argv){
    QCoreApplication::setAttribute(Qt::AA_UseDesktopOpenGL);QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
    auto format=QSurfaceFormat::defaultFormat();format.setColorSpace(QColorSpace(QColorSpace::SRgb));QSurfaceFormat::setDefaultFormat(format);
    QApplication app(argc,argv);app.setOrganizationName("OffsetMaker");app.setApplicationName("OffsetMaker");
    QCommandLineParser parser;parser.addHelpOption();parser.addOption({"project","Offset Maker project root (default: the checkout holding build-fast/dist/OffsetMaker)","path"});parser.process(app);const auto root=QDir(parser.isSet("project")?parser.value("project"):QDir(app.applicationDirPath()).absoluteFilePath("../../..")).absolutePath();
    QDir().mkpath(root+"/local/settings");QDir().mkpath(root+"/local/tmp");qputenv("TEMP",(root+"/local/tmp").toUtf8());qputenv("TMP",(root+"/local/tmp").toUtf8());
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,root+"/local/settings");QSettings::setPath(QSettings::IniFormat,QSettings::SystemScope,root+"/local/settings");QDir::setCurrent(app.applicationDirPath());
    qRegisterMetaType<NifValue>("NifValue");if(!NifModel::loadXML()||!KfmModel::loadXML())return 2;(void)Game::GameManager::get();
    try{auto* window=new NifSkope();window->setAttribute(Qt::WA_DeleteOnClose);auto* editor=new offset::Editor(window,root);window->show();QTimer::singleShot(0,editor,[editor,root]{try{editor->start();}catch(const std::exception& e){QFile f(root+"/local/startup-error.txt");if(f.open(QIODevice::WriteOnly))f.write(e.what());}});return app.exec();}
    catch(const std::exception& e){QFile f(root+"/local/startup-error.txt");if(f.open(QIODevice::WriteOnly))f.write(e.what());return 3;}
}
