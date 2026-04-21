#include "ofMain.h"
#include "ofApp.h"
#include "ofAppGLFWWindow.h"

//========================================================================
int main( ){

	// Main audio window on monitor 0
	ofGLFWWindowSettings settings;
	//settings.setSize(2880, 1750);
	//
	// optimized for zbook on gnome
	settings.setSize(3400, 2000);
	settings.windowMode = OF_WINDOW;
	settings.monitor = 0;
	auto mainWindow = ofCreateWindow(settings);

	auto app = std::make_shared<ofApp>();

	ofRunApp(mainWindow, app);
	ofRunMainLoop();

}
