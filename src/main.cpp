#include "ofMain.h"
#include "ofApp.h"
#include "ofAppGLFWWindow.h"

//========================================================================
int main( ){

	// Main audio window on monitor 0
	ofGLFWWindowSettings settings;
	settings.setSize(2880, 1500);
	settings.windowMode = OF_WINDOW;
	settings.monitor = 0;
	auto mainWindow = ofCreateWindow(settings);

	auto app = std::make_shared<ofApp>();

	ofRunApp(mainWindow, app);
	ofRunMainLoop();

}
