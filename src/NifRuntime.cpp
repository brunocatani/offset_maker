// NifSkope owns the reusable IPCsocket definitions in its entry-point file.
// Compile those definitions without replacing our application's entry point.
#include <QApplication>
#undef main
#define main offsetMakerUnusedNifSkopeEntryPoint
#include "src/main.cpp"
#undef main
