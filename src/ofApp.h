#pragma once

#include "ofMain.h"
#include "ofxOsc.h"

class ofApp : public ofBaseApp{

	public:

		void setup();
		void update();
		void draw();

		void keyPressed  (int key);
		void keyReleased(int key);
		void mouseMoved(int x, int y );
		void mouseDragged(int x, int y, int button);
		void mousePressed(int x, int y, int button);
		void mouseReleased(int x, int y, int button);
		void mouseEntered(int x, int y);
		void mouseExited(int x, int y);
		void windowResized(int w, int h);
		void dragEvent(ofDragInfo dragInfo);
		void gotMessage(ofMessage msg);

		void audioOut(ofSoundBuffer & buffer);
		void exit();

		void saveSettings();
		void loadSettings();
		void loadPreset(const string & name);

		void frequencyChanged(float & freq);
		void waveformLChanged(int & val);
		void waveformRChanged(int & val);

		ofSoundStream soundStream;

		int		sampleRate;

		vector <float> lAudio;
		vector <float> rAudio;
		int lAudioPos = 0;
		int rAudioPos = 0;

		//------------------- for the simple sine wave synthesis
		float 	phase;
		float 	phaseR  = 0.f;  // independent R phase accumulator (freq × multiplier)
		float 	phaseAdder;
		float 	phaseAdderTarget;

		// these are written by the main thread and snapshotted at the start of audioOut()
		float   panL           = 0.f;  // stereo pan of signal L (0=left, 1=right)
		float   panR           = 1.f;  // stereo pan of signal R
		float   freqMultiplierR = 1.f; // R frequency = targetFrequency × this

		//------------------- parameters (audio thread — must stay ofParameter)
		ofParameter<float> volumeL;
		ofParameter<float> volumeR;
		ofParameter<float> targetFrequency;
		ofParameter<float> phaseOffset;
		ofParameter<int> waveformL;   // 0=sine 1=square 2=sawtooth 3=bezier 4=noise
		ofParameter<int> waveformR;

		// all other params live in settings["presets"]["default"]
		string currentPreset = "default";
		ofJson settings;

	// OSC strobe control
	ofxOscSender oscSender;
	bool oscConnected = false;

	float lastOscSendTime = 0.0f;
	static const float OSC_SEND_INTERVAL; // seconds between state sends (0.02 = 50 Hz)

	void connectOsc();
	void sendStrobeState();

	// snap-sync (mode 2) change detection
	int   snapPrevOnUs   = -1;
	int   snapPrevOffUs  = -1;
	int   snapPrevR      = -1;
	int   snapPrevG      = -1;
	int   snapPrevB      = -1;
	int   snapPrevBright = -1;
	bool  snapSendSync   = false; // send sync=1 for exactly one packet on next change

	// bezier polylines
	struct DraggablePoint {
		glm::vec2 pos;
		bool bOver = false;
		bool bBeingDragged = false;
		float radius = 8.0f;
	};

	static const int   N_BEZIER_PTS    = 5;
	static const float BEZIER_Y_RANGE;
	static const int   WAVE_TABLE_SIZE  = 4096;
	static const float VOL_BEZIER_H;   // height of the volume envelope strip in pixels

	DraggablePoint bezierPts[2][N_BEZIER_PTS];
	ofPolyline bezierLines[2];
	float bezierCenterY[2];
	float waveTable[2][WAVE_TABLE_SIZE]; // precomputed waveform, safe to read from audio thread

	// volume envelope — one per channel (0=L, 1=R), looped over wall-clock time
	DraggablePoint volBezierPts[2][N_BEZIER_PTS];
	ofPolyline     volBezierLines[2];
	float          volBezierCenterY[2] = {};
	float          volLoopPhase[2]     = {};     // [0,1] current position in loop
	float          volLoopStartTime[2] = {};     // wall-clock anchor
	float          volLoopSecPrev[2]   = {4.f, 4.f};
	float          volumeModulator[2]  = {1.f, 1.f}; // written main thread, read audio thread

	void rebuildVolBezierLine(int c);
	void drawVolBezierLine(int c);

	ofVec2f waveVisDimensions = ofVec2f(1500,300);
	ofVec2f waveVisPosition = ofVec2f(1200,100);

	void rebuildBezierLines();
	void rebuildWaveTable(int channel);
	void drawChannelViz(float rectX, float rectY, float rectW, float rectH,
	                    const vector<float>& audio, int channel);

	void drawBezierLine(int channel);

	// keyboard gui
	int uiCursor = 0;
	ofVec2f guiKbPosition = ofVec2f(30, 30);
	ofFbo guiFbo;

	void drawGui();
	float getUiParamValue(const string & name);
	void  setUiParamValue(const string & name, float val);
	string getSelectableUiName(int idx);
	int    countSelectableUiItems();



};
