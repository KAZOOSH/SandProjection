#include "ofApp.h"
#include <chrono>
using namespace std::chrono;

const float ofApp::OSC_SEND_INTERVAL = 0.008f; // 8 ms — ~120 Hz
const float ofApp::VOL_BEZIER_H      = 80.f;  // pixels

//--------------------------------------------------------------
void ofApp::setup() {

    ofSetFrameRate(120);

	ofBackground(34, 34, 34);

	int bufferSize = 512;
	sampleRate = 44100;
	phase = 0;
	phaseAdder = 0.0f;
	phaseAdderTarget = 0.0f;

	lAudio.assign(bufferSize, 0.0);
	rAudio.assign(bufferSize, 0.0);

	volumeL.set("volume L", 0.1f, 0.0f, 1.0f);
	volumeR.set("volume R", 0.1f, 0.0f, 1.0f);
	waveformL.set("waveform L", 0, 0, 5);
	waveformR.set("waveform R", 0, 0, 5);
	phaseOffset.set("L/R phase", PI * 0.5, 0.0f, glm::two_pi<float>());
	targetFrequency.set("frequency", 0.0f, 0.0f, 50.0f);

	// init JSON defaults for params stored directly in settings
	auto & sp = settings["presets"]["default"];
	if (!sp.contains("strobeRatio"))      sp["strobeRatio"]      = 1.0f;
	if (!sp.contains("strobeDutyRatio"))  sp["strobeDutyRatio"]  = 0.5f;
	if (!sp.contains("strobePhaseUs"))    sp["strobePhaseUs"]    = 0;
	if (!sp.contains("strobeBrightness")) sp["strobeBrightness"] = 200;
	if (!sp.contains("freqMultiplierR"))  sp["freqMultiplierR"]  = 1.0f;
	if (!sp.contains("volLoopSecL"))      sp["volLoopSecL"]      = 4.0f;
	if (!sp.contains("volLoopSecR"))      sp["volLoopSecR"]      = 4.0f;
	if (!sp.contains("volWaveformL"))     sp["volWaveformL"]     = 3;
	if (!sp.contains("volWaveformR"))     sp["volWaveformR"]     = 3;
	if (!sp.contains("volEnvMinL"))       sp["volEnvMinL"]       = 0.0f;
	if (!sp.contains("volEnvMaxL"))       sp["volEnvMaxL"]       = 1.0f;
	if (!sp.contains("volEnvMinR"))       sp["volEnvMinR"]       = 0.0f;
	if (!sp.contains("volEnvMaxR"))       sp["volEnvMaxR"]       = 1.0f;
	for (int i = 0; i < N_MOD_LFOS; i++) {
		string px = "modLfo" + ofToString(i);
		if (!sp.contains(px + "Type"))   sp[px + "Type"]   = 0;
		if (!sp.contains(px + "Rate"))   sp[px + "Rate"]   = 1.0f;
		if (!sp.contains(px + "Static")) sp[px + "Static"] = 1.0f;
	}
	if (!sp.contains("modRoutes"))  sp["modRoutes"]  = ofJson::array();
	if (!sp.contains("oscInputs"))  sp["oscInputs"]  = ofJson::array();

	targetFrequency.addListener(this, &ofApp::frequencyChanged);
	waveformL.addListener(this, &ofApp::waveformLChanged);
	waveformR.addListener(this, &ofApp::waveformRChanged);

	// init two bezier polylines, left to right

	float w = waveVisDimensions.x - waveVisDimensions.y;
	float rVis = waveVisDimensions.y * 0.5;
	float ys[2] = { rVis*0.5f - 5.f, rVis * 1.5f + 5.f };
	for (int c = 0; c < 2; c++) {
		bezierCenterY[c] = ys[c];
		for (int i = 0; i < N_BEZIER_PTS; i++) {
			bezierPts[c][i].pos.x = baseBezierX[c][i] = (w / (N_BEZIER_PTS - 1)) * i;
			bezierPts[c][i].pos.y = baseBezierY[c][i] = ys[c];
		}
	}
	rebuildBezierLines();
	rebuildWaveTable(0);
	rebuildWaveTable(1);

	// init volume envelope beziers — L and R strips stacked below waveform area
	for (int c = 0; c < 2; c++) {
		volBezierCenterY[c] = rVis * 2.f + 20.f + (VOL_BEZIER_H + 10.f) * c + VOL_BEZIER_H * 0.5f;
		for (int i = 0; i < N_BEZIER_PTS; i++) {
			volBezierPts[c][i].pos.x = baseVolBezierX[c][i] = (w / (N_BEZIER_PTS - 1)) * i;
			volBezierPts[c][i].pos.y = baseVolBezierY[c][i] = volBezierCenterY[c];
		}
		rebuildVolBezierLine(c);
	}

	soundStream.printDeviceList();

	ofSoundStreamSettings settings;

	settings.setApi(ofSoundDevice::Api::ALSA);

	auto devices = soundStream.getMatchingDevices("default");
	if (!devices.empty()) {
		settings.setOutDevice(devices[0]);
	}

	settings.setOutListener(this);
	settings.sampleRate = sampleRate;
	settings.numOutputChannels = 2;
	settings.numInputChannels = 0;
	settings.bufferSize = bufferSize;
	soundStream.setup(settings);

	guiFbo.allocate(700, 800, GL_RGBA);
	modPanelFbo.allocate(700, 320, GL_RGBA);
	int lissajousSize = (int)waveVisDimensions.y; // 300 px — matches the square drawn in draw()
	lissajousFbo.allocate(lissajousSize, lissajousSize, GL_RGBA);

	loadSettings();
	connectOsc();
	connectOscReceiver();

	activeBlobs.insert(std::make_pair("closest", Blob()));
	activeBlobs.insert(std::make_pair("x", Blob()));
	activeBlobs.insert(std::make_pair("y", Blob()));
	for(auto& blob:activeBlobs){
	    blob.second.index = -1;
	}
}

//--------------------------------------------------------------
void ofApp::update() {
    auto t0 = high_resolution_clock::now();
    auto ms = [&](const char* label) {
        auto dt = duration_cast<microseconds>(
            high_resolution_clock::now() - t0).count();
        if (dt > 8000) ofLogWarning("perf") << label << " " << dt << " us";
        t0 = high_resolution_clock::now();
    };

    ofSetWindowTitle(ofToString(ofGetFrameRate()));
    auto & vp = settings["presets"][currentPreset];
    freqMultiplierR = vp.value("freqMultiplierR", 1.f);

    updateVolumeEnvelopes();      ms("updateVolumeEnvelopes");
    updateModSystem();            ms("updateModSystem");
    updatePresetTransitions();    ms("updatePresetTransitions");
    sendStrobeState();            ms("sendStrobeState");
}

//--------------------------------------------------------------
void ofApp::draw() {
    ofBackground(20);

	//drawChannelViz(32, 150, 960, 200, lAudio, 0);
	//drawChannelViz(32, 350, 960, 200, rAudio, 1);

	ofEnableAlphaBlending();
	ofSetLineWidth(1);

	int rVis = waveVisDimensions.y * 0.5;
	int wWave = waveVisDimensions.x - waveVisDimensions.y;
	int tPhase = phaseOffset / 2 / PI * WAVE_TABLE_SIZE;
	float dStep = float(WAVE_TABLE_SIZE) / float(wWave);

	ofPushMatrix();
	ofTranslate(waveVisPosition);
	ofSetColor(200);
	ofNoFill();

	// frames
	ofDrawRectangle(0,0,wWave,rVis-5);
	ofDrawRectangle(0,rVis+5,wWave,rVis-5);

	ofSetColor(80);
	ofDrawRectangle(0,rVis*0.5-2.5,wWave,1);
	ofDrawRectangle(0,rVis*1.5-5,wWave,1);

	// current play position
	ofSetColor(120);
	ofDrawRectangle(lAudioPos/ dStep,0,1,rVis);
	ofDrawRectangle(lAudioPos/ dStep,rVis+5,1,rVis);

	// draw functions
	ofSetColor(255);


	for (int c = 0; c < 2; c++) {
		int waveform = c == 0 ? waveformL : waveformR;
		float volume = c == 0 ? volumeL : volumeR;
		int sample = c == 0 ? lAudioPos : rAudioPos;

		// standard wave forms
		float scaleToFit = 1.0-(10/waveVisDimensions.y);
		if (waveform != 3) {
			for (size_t i = 1; i < wWave; ++i) {
			    int x0 = i-1 ;
				int y0 = waveTable[c][(int(x0 * dStep + (tPhase * c))) % WAVE_TABLE_SIZE] * rVis * volume* scaleToFit * 0.5 - 5 + rVis * 0.5 + rVis * c + 10 * c;
				int x1 = i;
				int y1 = waveTable[c][(int(x1 * dStep + (tPhase * c))) % WAVE_TABLE_SIZE] * rVis * volume* scaleToFit * 0.5 - 5 + rVis * 0.5 + rVis * c + 10 * c;
				ofDrawLine(x0,y0,x1,y1);
			}
		}
		// editable bezier wave
		else {
			drawBezierLine(c);
		}
	}

	// volume envelope strips — L and R
	{
		const string wfKeys[2]  = { "volWaveformL", "volWaveformR" };
		const string minKeys[2] = { "volEnvMinL",   "volEnvMinR"   };
		const string maxKeys[2] = { "volEnvMaxL",   "volEnvMaxR"   };
		auto & cp = settings["presets"][currentPreset];

		for (int c = 0; c < 2; c++) {
			float stripY  = volBezierCenterY[c] - VOL_BEZIER_H * 0.5f;
			float halfH   = VOL_BEZIER_H * 0.5f - 5.f;
			float bottom  = volBezierCenterY[c] + halfH;  // y for vol=0
			float top     = volBezierCenterY[c] - halfH;  // y for vol=1
			int   wf      = cp.value(wfKeys[c],  4);
			float envMin  = effParams.count(minKeys[c]) ? effParams.at(minKeys[c]) : cp.value(minKeys[c], 0.f);
			float envMax  = effParams.count(maxKeys[c]) ? effParams.at(maxKeys[c]) : cp.value(maxKeys[c], 1.f);
			float envMinY = ofMap(envMin, 0.f, 1.f, bottom, top);
			float envMaxY = ofMap(envMax, 0.f, 1.f, bottom, top);

			// strip frame and playhead
			ofSetColor(200);
			ofNoFill();
			ofDrawRectangle(0, stripY, wWave, VOL_BEZIER_H);
			ofSetColor(120);
			ofDrawRectangle(volLoopPhase[c] * wWave, stripY, 1, VOL_BEZIER_H);

			// envMin / envMax guide lines
			ofSetColor(200, 80, 50);   // red-ish = min
			ofDrawLine(0, envMinY, wWave, envMinY);
			ofSetColor(50, 200, 100);  // green = max
			ofDrawLine(0, envMaxY, wWave, envMaxY);

			if (wf == 4) {  // bezier
				drawVolBezierLine(c, envMin, envMax);
			} else {
				// draw waveform curve remapped into [envMin, envMax] range
				ofSetColor(255, 200, 50);
				for (int x = 1; x < (int)wWave; x++) {
					float t0 = (float)(x - 1) / wWave;
					float t1 = (float)x        / wWave;
					auto wfVal = [&](float t) -> float {
						switch (wf) {
						case 0: return volumeModulatorStaticVal[c];
						case 1: return 0.5f + 0.5f * sinf(t * glm::two_pi<float>());
						case 2: return (t < 0.5f) ? 1.f : 0.f;
						case 3: return t;
						case 5: return 1.f - fabsf(t * 2.f - 1.f);
						default: return 1.f;
						}
					};
					float y0 = ofMap(wfVal(t0), 0.f, 1.f, envMinY, envMaxY);
					float y1 = ofMap(wfVal(t1), 0.f, 1.f, envMinY, envMaxY);
					ofDrawLine(x - 1, y0, x, y1);
				}
			}
		}
	}

	// combined curve: waveform × envelope per channel
	drawCombinedCurve(0);
	drawCombinedCurve(1);

	// draw shape
	ofTranslate(wWave + rVis + 10, rVis);
	ofSetColor(200);
	ofDrawRectangle(-rVis,-rVis,rVis*2,rVis*2);

	ofSetColor(80);
	ofDrawRectangle(0,-rVis,1,rVis*2);
	ofDrawRectangle(-rVis,0,rVis*2,1);

	// Lissajous — rebuilt lazily on waveform/ratio/phase change
	rebuildLissajousFbo();
	ofSetColor(255);
	ofFill();
	lissajousFbo.draw(-rVis, -rVis, rVis * 2, rVis * 2);

	// live playhead dot at current audio position
	ofSetColor(255, 220, 50);
	ofDrawCircle(waveTable[0][lAudioPos] * (rVis - 4) * (float)volumeL,
	             waveTable[1][rAudioPos] * (rVis - 4) * (float)volumeR, 4);
	ofNoFill();
	ofPopMatrix();


	// Envelope Lissajous — same view with volume envelopes applied over one loop period
	ofPushMatrix();
	ofTranslate(waveVisPosition.x + wWave + rVis + 10, waveVisPosition.y + rVis + rVis * 2 + 20);
	ofSetColor(200);
	ofNoFill();
	ofDrawRectangle(-rVis, -rVis, rVis * 2, rVis * 2);
	ofSetColor(80);
	ofDrawRectangle(0, -rVis, 1, rVis * 2);
	ofDrawRectangle(-rVis, 0, rVis * 2, 1);
	drawEnvelopeLissajous();
	ofPopMatrix();

/* 	// draw strobe viz

	ofPushMatrix();
	ofTranslate(wWave + rVis + 10, rVis + 500);
	ofSetColor(200);
	ofDrawRectangle(-rVis,-rVis,rVis*2,rVis*2);

	ofSetColor(80);
	ofDrawRectangle(0,-rVis,1,rVis*2);
	ofDrawRectangle(-rVis,0,rVis*2,1);

	ofSetColor(255);


	for (size_t i = lAudioPos; i < rAudioPos+1; ++i) {
		int x0;
		int y0;
		if (i == 0) {
			x0 = waveTable[0][WAVE_TABLE_SIZE - 1] * rVis * volumeL;
			y0 = waveTable[1][(WAVE_TABLE_SIZE - 1 + tPhase) % WAVE_TABLE_SIZE] * rVis *volumeR;
		} else {
			x0 = waveTable[0][i - 1] * rVis * volumeL;
			y0 = waveTable[1][(i - 1 + tPhase) % WAVE_TABLE_SIZE] * rVis * volumeR;
		}

		int x1 = waveTable[0][i] * rVis * volumeL;
		int y1 = waveTable[1][(i + tPhase) % WAVE_TABLE_SIZE] * rVis * volumeR;

		ofDrawLine(x0, y0, x1, y1);
	}

	ofFill();
	ofDrawCircle(waveTable[0][lAudioPos] * rVis * volumeL,waveTable[1][rAudioPos] * rVis * volumeR,3);
	ofNoFill();
	*/
	ofPopMatrix();




	drawBlobViews();
	drawLidarView();
	drawGui();
	drawModPanel();
}


//--------------------------------------------------------------
void ofApp::keyPressed(int key) {
	if (key == '-' || key == '_') {
		volumeL = std::max((float)volumeL - 0.05f, 0.f);
		volumeR = std::max((float)volumeR - 0.05f, 0.f);
	} else if (key == '+' || key == '=') {
		volumeL = std::min((float)volumeL + 0.05f, 1.f);
		volumeR = std::min((float)volumeR + 0.05f, 1.f);
	}

	if (key == 'e') soundStream.stop();
	if (key == 'r') soundStream.start();

	if (key == 'l') {
		loadSettings();
	}

	if (key == 's') {
		saveSettings();
	} else if (key == 'S') { // shift+S — new preset named by timestamp
		string newName = ofGetTimestampString("%Y%m%d-%H%M%S");
		settings["presets"][newName] = settings["presets"][currentPreset]; // copy all current values
		currentPreset = newName;
		saveSettings();
	}

	// keyboard gui navigation
	if (key == OF_KEY_UP) {
		uiCursor = max(0, uiCursor - 1);
	} else if (key == OF_KEY_DOWN) {
		uiCursor = std::min(countSelectableUiItems() - 1, uiCursor + 1);
	} else if (key == OF_KEY_LEFT || key == OF_KEY_RIGHT) {
		string name = getSelectableUiName(uiCursor);
		if (name == "preset" && settings.contains("presets")) {
			vector<string> names;
			for (auto & [n, v] : settings["presets"].items()) names.push_back(n);
			sort(names.begin(), names.end());
			auto it  = find(names.begin(), names.end(), currentPreset);
			int  idx = (it != names.end()) ? (int)(it - names.begin()) : 0;
			idx = (key == OF_KEY_RIGHT) ? (idx + 1) % (int)names.size()
			                            : (idx - 1 + (int)names.size()) % (int)names.size();
			loadPreset(names[idx]);
		} else if (!name.empty() && settings.contains("ui")) {
			for (auto & elem : settings["ui"]) {
				if (elem.value("name", "") == name) {
					bool  big  = ofGetKeyPressed(OF_KEY_SHIFT);
					float step = big ? elem.value("stepMax", 1.f) : elem.value("step", 1.f);
					float cur  = getUiParamValue(name);
					setUiParamValue(name, cur + (key == OF_KEY_RIGHT ? step : -step));
					break;
				}
			}
		}
	}
}

//--------------------------------------------------------------
void ofApp::keyReleased(int key) {
}

//--------------------------------------------------------------
void ofApp::mouseMoved(int x, int y) {
	for (int c = 0; c < 2; c++)
		for (int i = 0; i < N_BEZIER_PTS; i++) {
			auto & p = bezierPts[c][i];
			p.bOver = glm::distance(p.pos + waveVisPosition, glm::vec2(x, y)) < p.radius;
		}
	for (int c = 0; c < 2; c++)
		for (int i = 0; i < N_BEZIER_PTS; i++) {
			auto & p = volBezierPts[c][i];
			p.bOver = glm::distance(p.pos + waveVisPosition, glm::vec2(x, y)) < p.radius;
		}
}

//--------------------------------------------------------------
void ofApp::mouseDragged(int x, int y, int button) {
	int maxH = waveVisDimensions.y * 0.25 - 5;
	bool movedWave = false;
	for (int c = 0; c < 2; c++)
		for (int i = 0; i < N_BEZIER_PTS; i++) {
			auto & p = bezierPts[c][i];
			if (p.bBeingDragged) {
				float clampedY = ofClamp(y, bezierCenterY[c] - maxH + waveVisPosition.y, bezierCenterY[c] + maxH + waveVisPosition.y);
				if (i == 0) {
					p.pos.y = clampedY - waveVisPosition.y;
					bezierPts[c][4].pos.y = clampedY - waveVisPosition.y;
					baseBezierY[c][0] = baseBezierY[c][4] = p.pos.y;
				} else {
					p.pos = { (float)x - waveVisPosition.x, clampedY - waveVisPosition.y };
					baseBezierX[c][i] = p.pos.x;
					baseBezierY[c][i] = p.pos.y;
				}
				movedWave = true;
			}
		}
	if (movedWave) rebuildBezierLines();

	float volHalfH = VOL_BEZIER_H * 0.5f - 5.f;
	for (int c = 0; c < 2; c++) {
		bool movedVol = false;
		for (int i = 0; i < N_BEZIER_PTS; i++) {
			auto & p = volBezierPts[c][i];
			if (p.bBeingDragged) {
				float clampedY = ofClamp(y,
					volBezierCenterY[c] - volHalfH + waveVisPosition.y,
					volBezierCenterY[c] + volHalfH + waveVisPosition.y);
				if (i == 0) {
					p.pos.y = clampedY - waveVisPosition.y;
					volBezierPts[c][4].pos.y = clampedY - waveVisPosition.y;
					baseVolBezierY[c][0] = baseVolBezierY[c][4] = p.pos.y;
				} else {
					p.pos = { (float)x - waveVisPosition.x, clampedY - waveVisPosition.y };
					baseVolBezierX[c][i] = p.pos.x;
					baseVolBezierY[c][i] = p.pos.y;
				}
				movedVol = true;
			}
		}
		if (movedVol) rebuildVolBezierLine(c);
	}
}

//--------------------------------------------------------------
void ofApp::mousePressed(int x, int y, int button) {
	bool hitPoint = false;
	for (int c = 0; c < 2; c++)
		for (int i = 0; i < N_BEZIER_PTS; i++) {
			if (i == 4) continue;
			auto & p = bezierPts[c][i];
			if (glm::distance(p.pos + waveVisPosition, glm::vec2(x, y)) < p.radius) {
				p.bBeingDragged = true;
				hitPoint = true;
			}
		}
	for (int c = 0; c < 2; c++)
		for (int i = 0; i < N_BEZIER_PTS; i++) {
			if (i == 4) continue;
			auto & p = volBezierPts[c][i];
			if (glm::distance(p.pos + waveVisPosition, glm::vec2(x, y)) < p.radius) {
				p.bBeingDragged = true;
				hitPoint = true;
			}
		}
}

//--------------------------------------------------------------
void ofApp::mouseReleased(int x, int y, int button) {
	for (int c = 0; c < 2; c++)
		for (int i = 0; i < N_BEZIER_PTS; i++)
			bezierPts[c][i].bBeingDragged = false;
	for (int c = 0; c < 2; c++)
		for (int i = 0; i < N_BEZIER_PTS; i++)
			volBezierPts[c][i].bBeingDragged = false;
}

//--------------------------------------------------------------
void ofApp::mouseEntered(int x, int y) {
}

//--------------------------------------------------------------
void ofApp::mouseExited(int x, int y) {
}

//--------------------------------------------------------------
void ofApp::windowResized(int w, int h) {
}

//--------------------------------------------------------------
void ofApp::frequencyChanged(float & freq) {
	phaseAdderTarget = (freq / (float)sampleRate) * glm::two_pi<float>();
	if (freq == 0.f) {
		phase      = 0.f;
		phaseR     = 0.f;
		phaseAdder = 0.f;
		lAudioPos  = 0;
		rAudioPos  = 0;
	}

    volumeFrequencyMultiplier = ofMap(freq, targetFrequency.getMin(), targetFrequency.getMax(), 1.0, volumeFrequencyMultiplierMin,true);
    volumeFrequencyMultiplier = powf(volumeFrequencyMultiplier, volumeFrequencyMultiplierShaper);

}

//--------------------------------------------------------------
void ofApp::waveformLChanged(int & val) {
	rebuildWaveTable(0);
}

//--------------------------------------------------------------
void ofApp::waveformRChanged(int & val) {
	rebuildWaveTable(1);
}

//--------------------------------------------------------------
void ofApp::exit() {
	//saveSettings();
}

//--------------------------------------------------------------
void ofApp::gotMessage(ofMessage msg) {
}

//--------------------------------------------------------------
void ofApp::dragEvent(ofDragInfo dragInfo) {
}
