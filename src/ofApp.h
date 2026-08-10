#pragma once

#include "ofMain.h"
#include "ofxOsc.h"
#include <future>
#include <chrono>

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

		float   freqMultiplierR = 1.f; // R frequency = targetFrequency × this; written main thread, read audio thread

	// ── Modulation system ────────────────────────────────────────────────────
	// A ModLFO is a free-running generator.  Its config lives in the preset JSON
	// as flat keys "modLfo{i}Type", "modLfo{i}Rate", "modLfo{i}Static" so it
	// integrates with the existing keyboard UI.
	struct ModLFO {
		int   type        = 0;   // 0=static  1=sine  2=square  3=saw  4=triangle
		float rate        = 1.f; // Hz
		float staticValue = 1.f; // output value when type==0
		float phase       = 0.f; // current phase [0,1], advanced by dt each frame
		float value       = 1.f; // current output [0,1]
	};

	// A ModRoute connects one LFO to one named parameter.
	// mode "mul": effectiveParam = base * lfoValue
	// mode "add": effectiveParam = base + (lfoValue - 0.5) * 2 * depth
	// Routes are stored in the preset JSON as "modRoutes": [ {…}, … ]
	// and are NOT exposed in the keyboard UI — edit settings.json directly.
	struct ModRoute {
		int    lfo        = 0;
		string oscAddress;      // if non-empty, use OSC input value instead of LFO
		int    oscArgIndex = 0; // which argument of the OSC message to use
		string target;
		float  depth      = 1.f;
		bool   multiply   = false;
		float  remapInMin = 0.f, remapInMax = 1.f;
		float  remapOutMin = 0.f, remapOutMax = 1.f;
		string remapCurve = "linear";
		float  remapExponent = 2.f;
	};

	static const int N_MOD_LFOS = 2;
	ModLFO           modLFOs[N_MOD_LFOS];
	vector<ModRoute>   modRoutes;
	map<string, float> effParams;   // effective values after mod-matrix, updated each frame
	float              lastFrameTime = 0.f;

	// effective param values written by main thread, snapshotted in audioOut()
	float effVolumeL   = 1.f;
	float effVolumeR   = 1.f;
	float effFreqMultR = 1.f;
	float effPhaseOff  = 0.f;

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

		float presetEnterTime    = 0.f;
		float transitionCooldown = 0.f;
		void  updatePresetTransitions();
		void  startPresetTransition(const string & toPreset, float duration);

		map<string, float> transitionFromParams;
		float transitionStartTime   = 0.f;
		float transitionDurationSec = 0.f;
		bool  inTransition          = false;

	// OSC strobe control
	ofxOscSender   oscSender;
	ofxOscReceiver oscReceiver;
	bool oscConnected = false;

	float lastOscSendTime = 0.0f;
	static const float OSC_SEND_INTERVAL;

	// Async strobe send — keeps blocking UDP sends off the main thread
	std::future<void> strobeSendFuture;

	map<string, float> oscInputValues; // compound key "address#argIndex" -> remapped value

	void connectOsc();
	void connectOscReceiver();
	void sendStrobeState();

	// ── Lidar cluster tracking ───────────────────────────────────────────────
	struct LidarCluster {
		int   id         = 0;
		float angle      = 0.f; // degrees
		float dist       = 0.f; // metres
		int   pointCount = 0;
	};
	vector<LidarCluster> lidarClusters; // rebuilt every frame from incoming bundle
	float lidarOccupation = 0.f;
	float lidarActivity   = 0.f;

	// ── Leap blob tracking ────────────────────────────────────────────────────
	struct Blob {
		int   index  = 0;   // original blob index from OSC address
		float dist   = 0.f; // perpendicular distance to query line (m)
		float height = 0.f; // signed projection along line direction (m)
		float angle  = 0.f; // rotation around line axis (deg)
		float vx     = 0.f;
		float vy     = 0.f;
		float vz     = 0.f;
		float speed  = 0.f;
	};
	vector<Blob> blobs; // rebuilt every frame from incoming bundle

	size_t maxBlobsPerSide = 2; // TODO - json
	float blobGroupAngleBegin = 45;
	map<string,Blob> activeBlobs;

	// Accumulated stats — increased by each /leap/stats frame value,
	// decayed per second at rate leapOccupationDecay / leapActivityDecay.
	float leapOccupation = 0.f;
	float activity   = 0.f;
	float stress = 0.f;

	// bezier polylines
	struct DraggablePoint {
		glm::vec2 pos;
		bool bOver = false;
		bool bBeingDragged = false;
		float radius = 8.0f;
	};

	static const int   N_BEZIER_PTS      = 5;
	static const float BEZIER_Y_RANGE;
	static const int   WAVE_TABLE_SIZE   = 4096;
	static const float VOL_BEZIER_H;
	static const int   VOL_BEZIER_LUT_N  = 1024; // pre-sampled bezier envelope lookup table

	DraggablePoint bezierPts[2][N_BEZIER_PTS];
	ofPolyline bezierLines[2];
	float bezierCenterY[2];
	float baseBezierY[2][N_BEZIER_PTS] = {};
	float baseBezierX[2][N_BEZIER_PTS] = {};
	float waveTable[2][WAVE_TABLE_SIZE]; // precomputed waveform, safe to read from audio thread

	// volume envelope — one per channel (0=L, 1=R), looped over wall-clock time
	DraggablePoint volBezierPts[2][N_BEZIER_PTS];
	ofPolyline     volBezierLines[2];
	float          volBezierLUT[2][VOL_BEZIER_LUT_N] = {}; // rebuilt in rebuildVolBezierLine()
	float          baseVolBezierY[2][N_BEZIER_PTS] = {};
	float          baseVolBezierX[2][N_BEZIER_PTS] = {};
	float          volBezierCenterY[2] = {};
	float          volLoopPhase[2]     = {};     // [0,1] current position in loop
	float          volLoopStartTime[2] = {};     // wall-clock anchor
	float          volLoopSecPrev[2]   = {4.f, 4.f};
	float          volumeModulator[2]  = {1.f, 1.f}; // written main thread, read audio thread
	float           volumeModulatorStaticVal[2] = {1.0f,1.0f};
	float           volumeFrequencyMultiplier = 1.0;
	float           volumeFrequencyMultiplierMin = 0.1;
	float           volumeFrequencyMultiplierShaper = 2;

	void rebuildVolBezierLine(int c);
	void drawVolBezierLine(int c, float envMin, float envMax);
	void syncBezierFromPreset(ofJson & p);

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
	ofFbo modPanelFbo;
	ofFbo lissajousFbo;

	// change-detection for lazy Lissajous rebuild
	float lissajousPrevFreqMult = -999.f;
	float lissajousPrevPhaseOff = -999.f;
	int   lissajousPrevWfL      = -1;
	int   lissajousPrevWfR      = -1;

	void rebuildLissajousFbo();
	void drawEnvelopeLissajous();

	void updateVolumeEnvelopes();
	void updateModSystem();

	void drawGui();
	void drawModPanel();
	void drawBlobViews();
	void drawLidarView();
	void drawCombinedCurve(int c);
	float getUiParamValue(const string & name);
	void  setUiParamValue(const string & name, float val);
	string getSelectableUiName(int idx);
	int    countSelectableUiItems();



};
