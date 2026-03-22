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

	// Strobe window fullscreen on monitor 1
	ofGLFWWindowSettings strobeSettings;
	strobeSettings.setSize(1920, 1080);
	strobeSettings.windowMode = OF_FULLSCREEN;
	strobeSettings.monitor = 1;
	strobeSettings.decorated = false;
	auto strobeWindow = ofCreateWindow(strobeSettings);

	auto app = std::make_shared<ofApp>();

	// Hook strobe window events to the same app
	ofAddListener(strobeWindow->events().update, app.get(), &ofApp::updateStrobe);
	ofAddListener(strobeWindow->events().draw, app.get(), &ofApp::drawStrobe);

	ofRunApp(mainWindow, app);
	ofRunMainLoop();

}
