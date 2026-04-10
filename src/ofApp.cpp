#include "ofApp.h"

const float ofApp::OSC_SEND_INTERVAL = 0.02f; // 20 ms — 50 Hz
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
	if (!sp.contains("strobeSync"))       sp["strobeSync"]       = 1;
	if (!sp.contains("strobeRatio"))      sp["strobeRatio"]      = 1.0f;
	if (!sp.contains("strobeDutyRatio"))  sp["strobeDutyRatio"]  = 0.5f;
	if (!sp.contains("strobePhaseUs"))    sp["strobePhaseUs"]    = 0;
	if (!sp.contains("strobeColorR"))     sp["strobeColorR"]     = 255;
	if (!sp.contains("strobeColorG"))     sp["strobeColorG"]     = 255;
	if (!sp.contains("strobeColorB"))     sp["strobeColorB"]     = 255;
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
	float ys[2] = { rVis*0.5 - 5, rVis * 1.5 + 5 };
	for (int c = 0; c < 2; c++) {
		bezierCenterY[c] = ys[c];
		for (int i = 0; i < N_BEZIER_PTS; i++) {
			bezierPts[c][i].pos.x =  (w / (N_BEZIER_PTS - 1)) * i;
			bezierPts[c][i].pos.y = ys[c];
		}
	}
	rebuildBezierLines();
	rebuildWaveTable(0);
	rebuildWaveTable(1);

	// init volume envelope beziers — L and R strips stacked below waveform area
	for (int c = 0; c < 2; c++) {
		volBezierCenterY[c] = rVis * 2.f + 20.f + (VOL_BEZIER_H + 10.f) * c + VOL_BEZIER_H * 0.5f;
		for (int i = 0; i < N_BEZIER_PTS; i++) {
			volBezierPts[c][i].pos.x = (w / (N_BEZIER_PTS - 1)) * i;
			volBezierPts[c][i].pos.y = volBezierCenterY[c]; // flat = 50% volume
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

	guiFbo.allocate(700, 400, GL_RGBA);
	modPanelFbo.allocate(700, 320, GL_RGBA);

	loadSettings();
	connectOsc();
	connectOscReceiver();
}

//--------------------------------------------------------------
void ofApp::update() {
    ofSetWindowTitle(ofToString(ofGetFrameRate()));
    sendStrobeState();

    // sync audio-thread scalars from preset JSON
    auto & vp = settings["presets"][currentPreset];
    freqMultiplierR = vp.value("freqMultiplierR", 1.f);

    // advance volume envelope loops and compute modulators for L and R
    const string loopSecKeys[2]  = { "volLoopSecL",  "volLoopSecR"  };
    const string waveformKeys[2] = { "volWaveformL", "volWaveformR" };
    float now = ofGetElapsedTimef();
    for (int c = 0; c < 2; c++) {
        float loopSec = vp.value(loopSecKeys[c], 4.0f);
        if (loopSec > 0.f) {
            if (loopSec != volLoopSecPrev[c]) {
                volLoopStartTime[c] = now - volLoopPhase[c] * loopSec;
                volLoopSecPrev[c]   = loopSec;
            }
            volLoopPhase[c] = fmod(now - volLoopStartTime[c], loopSec) / loopSec;
        }
        float t  = volLoopPhase[c];
        int   wf = vp.value(waveformKeys[c], 3);
        float sample = 1.f;
        switch (wf) {
        case 0: sample = volumeModulatorStaticVal[c]; break;
        case 1: sample = 0.5f + 0.5f * sinf(t * glm::two_pi<float>()); break;
        case 2: sample = (t < 0.5f) ? 1.f : 0.f; break;
        case 3: sample = t; break;
        case 4:
            if (!volBezierLines[c].getVertices().empty()) {
                glm::vec3 pt = volBezierLines[c].getPointAtPercent(t);
                float halfH  = VOL_BEZIER_H * 0.5f - 5.f;
                sample = ofClamp(ofMap(pt.y, volBezierCenterY[c] + halfH, volBezierCenterY[c] - halfH, 0.f, 1.f), 0.f, 1.f);
            }
            break;
        case 5: sample = 1.f - fabsf(t * 2.f - 1.f); break; // triangle
        }
        // remap envelope output from [0,1] to [envMin, envMax]
        const string minKeys[2] = { "volEnvMinL", "volEnvMinR" };
        const string maxKeys[2] = { "volEnvMaxL", "volEnvMaxR" };
        float envMin = vp.value(minKeys[c], 0.f);
        float envMax = vp.value(maxKeys[c], 1.f);
        volumeModulator[c] = ofMap(sample, 0.f, 1.f, envMin, envMax);
    }

    // ── Mod LFOs ─────────────────────────────────────────────────────────────
    float dt = ofClamp(now - lastFrameTime, 0.f, 0.05f);
    lastFrameTime = now;

    for (int i = 0; i < N_MOD_LFOS; i++) {
        string px = "modLfo" + ofToString(i);
        modLFOs[i].type        = vp.value(px + "Type",   0);
        modLFOs[i].rate        = vp.value(px + "Rate",   1.f);
        modLFOs[i].staticValue = vp.value(px + "Static", 1.f);

        modLFOs[i].phase = fmod(modLFOs[i].phase + modLFOs[i].rate * dt, 1.f);
        float t = modLFOs[i].phase;
        switch (modLFOs[i].type) {
        case 0: modLFOs[i].value = modLFOs[i].staticValue; break;
        case 1: modLFOs[i].value = 0.5f + 0.5f * sinf(t * glm::two_pi<float>()); break;
        case 2: modLFOs[i].value = (t < 0.5f) ? 1.f : 0.f; break;
        case 3: modLFOs[i].value = t; break;
        case 4: modLFOs[i].value = 1.f - fabsf(t * 2.f - 1.f); break;
        }
    }

    // ── Mod routes — apply to base param values ───────────────────────────────
    // Helpers to look up min/max from the UI metadata
    auto paramMin = [&](const string & n) -> float {
        for (auto & e : settings["ui"])
            if (e.value("name","") == n) return e.value("min", -1e9f);
        return -1e9f;
    };
    auto paramMax = [&](const string & n) -> float {
        for (auto & e : settings["ui"])
            if (e.value("name","") == n) return e.value("max",  1e9f);
        return  1e9f;
    };

    // ── Poll OSC receiver — remap incoming floats per preset oscInputs config ──
    while (oscReceiver.hasWaitingMessages()) {
        ofxOscMessage msg;
        oscReceiver.getNextMessage(msg);
        if (msg.getNumArgs() < 1) continue;
        string addr = msg.getAddress();
        for (auto & inp : vp.value("oscInputs", ofJson::array())) {
            if (inp.value("address", "") == addr) {
                float raw    = msg.getArgAsFloat(0);
                float inMin  = inp.value("inMin",  0.f);
                float inMax  = inp.value("inMax",  1.f);
                float outMin = inp.value("outMin", 0.f);
                float outMax = inp.value("outMax", 1.f);
                oscInputValues[addr] = ofMap(raw, inMin, inMax, outMin, outMax, true);
                break;
            }
        }
    }

    // Reload routes from preset JSON (cheap for typical route counts)
    modRoutes.clear();
    for (auto & r : vp.value("modRoutes", ofJson::array())) {
        ModRoute mr;
        mr.lfo        = r.value("lfo",        0);
        mr.oscAddress = r.value("oscAddress",  string(""));
        mr.target     = r.value("target",      string(""));
        mr.depth      = r.value("depth",       1.f);
        mr.multiply   = r.value("multiply",    false);
        bool validSrc = !mr.oscAddress.empty() || (mr.lfo >= 0 && mr.lfo < N_MOD_LFOS);
        if (!mr.target.empty() && validSrc)
            modRoutes.push_back(mr);
    }

    // Start from UI base values, apply each route in order
    map<string, float> eff;
    auto getEff = [&](const string & n) -> float {
        auto it = eff.find(n);
        return it != eff.end() ? it->second : getUiParamValue(n);
    };
    for (auto & route : modRoutes) {
        float lfoVal = route.oscAddress.empty()
            ? modLFOs[route.lfo].value
            : (oscInputValues.count(route.oscAddress) ? oscInputValues.at(route.oscAddress) : 0.f);
        float base   = getEff(route.target);
        float result = route.multiply
            ? base * lfoVal
            : ofClamp(base + (lfoVal - 0.5f) * 2.f * route.depth,
                      paramMin(route.target), paramMax(route.target));
        eff[route.target] = result;
    }

    // Keep a copy for the GUI
    effParams = eff;

    // Publish effective values for the audio thread
    effVolumeL   = eff.count("volumeL")        ? eff["volumeL"]        : (float)volumeL;
    effVolumeR   = eff.count("volumeR")        ? eff["volumeR"]        : (float)volumeR;
    effFreqMultR = eff.count("freqMultiplierR") ? eff["freqMultiplierR"]: freqMultiplierR;
    effPhaseOff  = eff.count("phaseOffset")     ? eff["phaseOffset"]    : (float)phaseOffset;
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
			float envMin  = cp.value(minKeys[c], 0.f);
			float envMax  = cp.value(maxKeys[c], 1.f);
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

	// draw shape
	ofTranslate(wWave + rVis + 10, rVis);
	ofSetColor(200);
	ofDrawRectangle(-rVis,-rVis,rVis*2,rVis*2);

	ofSetColor(80);
	ofDrawRectangle(0,-rVis,1,rVis*2);
	ofDrawRectangle(-rVis,0,rVis*2,1);

	ofSetColor(255);

	for (size_t i = 0; i < WAVE_TABLE_SIZE; ++i) {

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
	ofPopMatrix();


	// draw strobe viz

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
	ofPopMatrix();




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
				} else {
					p.pos = { (float)x - waveVisPosition.x, clampedY - waveVisPosition.y };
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
				} else {
					p.pos = { (float)x - waveVisPosition.x, clampedY - waveVisPosition.y };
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
void ofApp::audioOut(ofSoundBuffer & buffer) {
	// snapshot all main-thread values once per buffer
	float vL     = effVolumeL;    // base volume after mod-matrix
	float vR     = effVolumeR;
	float vModL  = volumeModulator[0]; // vol-envelope multiplier (applied on top)
	float vModR  = volumeModulator[1];
	float fMulR  = effFreqMultR;
	float offset = effPhaseOff;
	phaseAdder = 0.95f * phaseAdder + 0.05f * phaseAdderTarget;

	// Pos offset: fixed phase shift applied to R's table lookup
	int offsetIdx = (int)(offset / glm::two_pi<float>() * WAVE_TABLE_SIZE);
	const float twoPI = glm::two_pi<float>();

	for (size_t i = 0; i < buffer.getNumFrames(); i++) {
		// L phase — advances at base frequency
		phase += phaseAdder;
		if (phase > twoPI) phase -= twoPI;

		// R phase — advances at freq × multiplier, independently
		phaseR += phaseAdder * fMulR;
		if (phaseR > twoPI) phaseR -= twoPI;

		int idx  = (int)(phase  / twoPI * WAVE_TABLE_SIZE) % WAVE_TABLE_SIZE;
		int idxR = ((int)(phaseR / twoPI * WAVE_TABLE_SIZE) + offsetIdx + WAVE_TABLE_SIZE) % WAVE_TABLE_SIZE;

		lAudio[i] = buffer[i * buffer.getNumChannels()]     = waveTable[0][idx]  * vL * vModL;
		rAudio[i] = buffer[i * buffer.getNumChannels() + 1] = waveTable[1][idxR] * vR * vModR;
		lAudioPos = idx;
		rAudioPos = idxR;
	}
}

//--------------------------------------------------------------
void ofApp::drawChannelViz(float rectX, float rectY, float rectW, float rectH,
	const vector<float> & audio, int channel) {
	const float r = rectH * 0.35f;
	const float cx = rectX + r + 8;
	const float cy = rectY + rectH * 0.5f;
	const float waveX = cx + r + 15;
	const float waveW = rectX + rectW - waveX;

	ofColor waveColor(245, 58, 135);

	// label + outer rect
	ofSetColor(225);
	ofDrawBitmapString(channel == 0 ? "Left Channel" : "Right Channel", rectX + 4, rectY + 14);
	ofNoFill();
	ofSetColor(80, 80, 80);
	ofSetLineWidth(1);
	ofDrawRectangle(rectX, rectY, rectW, rectH);

	// circle
	ofSetColor(55, 55, 55);
	ofDrawCircle(cx, cy, r);
	ofSetColor(40, 40, 40);
	ofDrawLine(cx - r, cy, cx + r, cy);
	ofDrawLine(cx, cy - r, cx, cy + r);

	// rotating phase dot — y-inverted so positive phase = upward (matches audio convention)
	float p = (channel == 0) ? (float)phase : ((float)phase + (float)phaseOffset);
	float px = cx + r * cos(p);
	float py = cy - r * sin(p); // invert y: positive amplitude = up

	ofSetColor(waveColor, 160);
	ofSetLineWidth(1.5f);
	ofDrawLine(cx, cy, px, py);
	ofFill();
	ofSetColor(waveColor);
	ofDrawCircle(px, py, 5);

	// newest sample is at the LEFT (closest to circle), oldest scrolls right
	float currentSample = audio.empty() ? 0.f : audio.back();
	float currentWaveY = cy - currentSample * r;

	// connection line from circle point to current waveform position
	ofSetColor(waveColor.r, waveColor.g, waveColor.b, 50);
	ofSetLineWidth(1);
	ofDrawLine(px, py, waveX, currentWaveY);
	ofFill();
	ofSetColor(waveColor);
	ofDrawCircle(waveX, currentWaveY, 4);

	// waveform — reversed so newest sample is left (connected to circle)
	ofNoFill();
	ofSetColor(waveColor);
	ofSetLineWidth(2);
	ofBeginShape();
	for (size_t i = 0; i < audio.size(); i++) {
		float wx = ofMap(i, 0, audio.size() - 1, waveX + waveW, waveX, true);
		ofVertex(wx, cy - audio[i] * r);
	}
	ofEndShape(false);
}

//--------------------------------------------------------------
void ofApp::rebuildBezierLines() {
	// Layout: pts[0]=left anchor, pts[1]=handle, pts[2]=mid anchor, pts[3]=handle, pts[4]=right anchor
	for (int c = 0; c < 2; c++) {
		auto & p = bezierPts[c];
		bezierLines[c].clear();
		bezierLines[c].addVertex(p[0].pos.x, p[0].pos.y);
		bezierLines[c].bezierTo(p[1].pos.x, p[1].pos.y, p[1].pos.x, p[1].pos.y, p[2].pos.x, p[2].pos.y);
		bezierLines[c].bezierTo(p[3].pos.x, p[3].pos.y, p[3].pos.x, p[3].pos.y, p[4].pos.x, p[4].pos.y);
		// if bezier is selected for this channel, update its wave table
		int wf = (c == 0) ? (int)waveformL : (int)waveformR;
		if (wf == 3) rebuildWaveTable(c);
	}
}

//--------------------------------------------------------------
// Waveforms: 0=sine  1=square  2=sawtooth  3=bezier  4=noise
void ofApp::rebuildWaveTable(int c) {
	int wf = (c == 0) ? (int)waveformL : (int)waveformR;
	for (int i = 0; i < WAVE_TABLE_SIZE; i++) {
		float t = (float)i / WAVE_TABLE_SIZE;
		float ph = t * glm::two_pi<float>();
		float sample;
		switch (wf) {
		case 0:
			sample = sin(ph);
			break;
		case 1:
			sample = (sin(ph) >= 0.f) ? 1.f : -1.f;
			break;
		case 2:
			sample = ofMap(t, 0.f, 1.f, -1.f, 1.f);
			break;
		case 3: {
			int maxH = waveVisDimensions.y * 0.25 - 5;

			glm::vec3 pt = bezierLines[c].getPointAtPercent(t);
			sample = ofClamp(
				ofMap(pt.y, bezierCenterY[c] + maxH, bezierCenterY[c] - maxH, -1.f, 1.f),
				-1.f, 1.f);
			break;
		}
		case 4: {
            if (t <= 0.125) {
                sample = 1.0;
            }else if (t<= 0.375) {
                sample = ofMap(t, 0.125f, 0.375f, 1.f, -1.f);
            }else if (t<= 0.625) {
                sample = -1.f;
            }else if (t<= 0.875) {
                sample = ofMap(t, 0.625f, 0.875f, -1.f, 1.f);
            }else{
                sample = 1.f;
            }
			break;
		}
		default:
			sample = ofRandom(-1.f, 1.f);
			break; // noise
		}
		waveTable[c][i] = sample;
	}
}

void ofApp::drawBezierLine(int channel) {
	// draw bezier polylines
	//ofEnableAlphaBlending();
	auto & p = bezierPts[channel];

	// handle lines: anchor -> handle
	ofSetColor(200);
	ofSetLineWidth(1);
	ofDrawLine(p[0].pos.x, p[0].pos.y, p[1].pos.x, p[1].pos.y);
	ofDrawLine(p[2].pos.x, p[2].pos.y, p[1].pos.x, p[1].pos.y);
	ofDrawLine(p[2].pos.x, p[2].pos.y, p[3].pos.x, p[3].pos.y);
	ofDrawLine(p[4].pos.x, p[4].pos.y, p[3].pos.x, p[3].pos.y);

	// curve
	ofSetColor(255);
	//ofSetLineWidth(2);
	bezierLines[channel].draw();

	// control points
	for (int i = 0; i < N_BEZIER_PTS; i++) {
		bool isAnchor = (i == 0 || i == 2 || i == 4);
		if (p[i].bOver || p[i].bBeingDragged)
			ofFill();
		else
			ofNoFill();
		ofSetColor(255);
		if (isAnchor)
			ofDrawCircle(p[i].pos, p[i].radius);
		else
			ofDrawRectangle(p[i].pos.x - p[i].radius * 0.7f, p[i].pos.y - p[i].radius * 0.7f, p[i].radius * 1.4f, p[i].radius * 1.4f);
	}
	/*
	// bezier phase dot — show for channels with bezier selected
	{
		float t = fmod(phase, glm::two_pi<float>()) / glm::two_pi<float>();
		float waveformLeftX = 32 + 200 + 15; // matches waveX in drawChannelViz
		float channelCenterY[2] = { 150 + 100.f, 350 + 100.f };
		int wf[2] = { waveformL, waveformR };
		for (int c = 0; c < 2; c++) {
			if (wf[channel] != 3 || bezierLines[channel].getVertices().empty()) continue;
			glm::vec3 pt = bezierLines[c].getPointAtPercent(t);
			ofFill();
			ofSetColor(255, 255, 80);
			ofDrawCircle(pt.x, pt.y, 8);
			ofSetColor(255, 255, 80, 60);
			ofSetLineWidth(1);
			ofDrawLine(pt.x, pt.y, waveformLeftX, channelCenterY[channel] - (channel == 0 ? lAudio[0] : rAudio[0]) * 70);
		}
		}*/
}

//--------------------------------------------------------------
void ofApp::rebuildVolBezierLine(int c) {
	auto & p = volBezierPts[c];
	volBezierLines[c].clear();
	volBezierLines[c].addVertex(p[0].pos.x, p[0].pos.y);
	volBezierLines[c].bezierTo(p[1].pos.x, p[1].pos.y, p[1].pos.x, p[1].pos.y, p[2].pos.x, p[2].pos.y);
	volBezierLines[c].bezierTo(p[3].pos.x, p[3].pos.y, p[3].pos.x, p[3].pos.y, p[4].pos.x, p[4].pos.y);
}

//--------------------------------------------------------------
void ofApp::drawVolBezierLine(int c, float envMin, float envMax) {
	auto & p    = volBezierPts[c];
	float wWave = waveVisDimensions.x - waveVisDimensions.y;
	float halfH = VOL_BEZIER_H * 0.5f - 5.f;
	float bottom = volBezierCenterY[c] + halfH;  // y for vol=0
	float top    = volBezierCenterY[c] - halfH;  // y for vol=1
	float envMinY = ofMap(envMin, 0.f, 1.f, bottom, top);
	float envMaxY = ofMap(envMax, 0.f, 1.f, bottom, top);

	// handle lines (dim)
	ofSetColor(100);
	ofSetLineWidth(1);
	ofDrawLine(p[0].pos.x, p[0].pos.y, p[1].pos.x, p[1].pos.y);
	ofDrawLine(p[2].pos.x, p[2].pos.y, p[1].pos.x, p[1].pos.y);
	ofDrawLine(p[2].pos.x, p[2].pos.y, p[3].pos.x, p[3].pos.y);
	ofDrawLine(p[4].pos.x, p[4].pos.y, p[3].pos.x, p[3].pos.y);

	// raw bezier shape (dim) — shows the [0,1] input curve
	ofSetColor(255, 200, 50, 60);
	volBezierLines[c].draw();

	// remapped output curve — same shape squished to [envMin, envMax]
	ofSetColor(255, 200, 50);
	ofPolyline remapped;
	for (auto & v : volBezierLines[c].getVertices()) {
		float sample = ofClamp(ofMap(v.y, bottom, top, 0.f, 1.f), 0.f, 1.f);
		float y      = ofMap(sample, 0.f, 1.f, envMinY, envMaxY);
		remapped.addVertex(v.x, y, 0);
	}
	remapped.draw();

	// control points
	for (int i = 0; i < N_BEZIER_PTS; i++) {
		bool isAnchor = (i == 0 || i == 2 || i == 4);
		if (p[i].bOver || p[i].bBeingDragged) ofFill();
		else                                   ofNoFill();
		ofSetColor(255, 200, 50);
		if (isAnchor)
			ofDrawCircle(p[i].pos, p[i].radius);
		else
			ofDrawRectangle(p[i].pos.x - p[i].radius * 0.7f, p[i].pos.y - p[i].radius * 0.7f, p[i].radius * 1.4f, p[i].radius * 1.4f);
	}
}

//--------------------------------------------------------------
void ofApp::connectOscReceiver() {
	int port = settings.value("/oscReceiver/port"_json_pointer, 9000);
	oscReceiver.setup(port);
}

//--------------------------------------------------------------
void ofApp::connectOsc() {
	string ip   = settings.value("/strobe/ip"_json_pointer,   string("127.0.0.1"));
	int    port = settings.value("/strobe/port"_json_pointer, 1234);
	if (ip.empty()) ip = "127.0.0.1";
	oscSender.setup(ip, port);
	oscConnected = true;
}

//--------------------------------------------------------------
// Called every update(). Sends full strobe state every OSC_SEND_INTERVAL seconds.
void ofApp::sendStrobeState() {
	if (!oscConnected) return;
	float now = ofGetElapsedTimef();
	if (now - lastOscSendTime < OSC_SEND_INTERVAL) return;
	lastOscSendTime = now;

	auto & p = settings["presets"][currentPreset];
	float freqRatio   = p.value("strobeRatio",     1.0f);
	float strobeFreq  = (float)targetFrequency * freqRatio;
	float dutyRatio   = ofClamp(p.value("strobeDutyRatio", 0.5f), 0.01f, 0.99f);
	int   periodUs    = (strobeFreq > 0.01f) ? (int)(1000000.0f / strobeFreq) : 100000;
	int   onUs        = (int)(periodUs * dutyRatio);
	int   offUs       = periodUs - onUs;
	int   sync        = p.value("strobeSync", 1);
	int   r           = p.value("strobeColorR",     255);
	int   g           = p.value("strobeColorG",     255);
	int   b           = p.value("strobeColorB",     255);
	int   brightness  = p.value("strobeBrightness", 200);

	// snap-sync (mode 2): on parameter change, send sync=1 for exactly one packet,
	// then revert to free-run so the Arduino phase-preserving logic takes over.
	if (sync == 2) {
		bool changed = (onUs != snapPrevOnUs || offUs != snapPrevOffUs ||
		                r    != snapPrevR    || g     != snapPrevG     ||
		                b    != snapPrevB    || brightness != snapPrevBright);
		if (changed) {
			snapPrevOnUs   = onUs;   snapPrevOffUs  = offUs;
			snapPrevR      = r;      snapPrevG      = g;
			snapPrevB      = b;      snapPrevBright = brightness;
			snapSendSync   = true;
		}
		sync = snapSendSync ? 1 : 0;
		snapSendSync = false;
	}

	float audioPhaseNorm = fmod((float)phase / glm::two_pi<float>(), 1.0f);
	int   syncPosUs      = (int)(fmod(audioPhaseNorm * freqRatio, 1.0f) * periodUs);
	int   phaseOffsetUs  = p.value("strobePhaseUs", 0);
	syncPosUs = (int)(((long)syncPosUs + phaseOffsetUs) % periodUs);
	if (syncPosUs < 0) syncPosUs += periodUs;

	ofxOscMessage m;
	m.setAddress("/strobe/state");
	m.addIntArg(onUs);
	m.addIntArg(offUs);
	m.addIntArg(syncPosUs);
	m.addIntArg(r);
	m.addIntArg(g);
	m.addIntArg(b);
	m.addIntArg(brightness);
	m.addIntArg(sync);
	oscSender.sendMessage(m, false);
}


void ofApp::drawModPanel() {
	static const string typeNames[] = { "static", "sine", "square", "saw", "triangle" };

	const int LINE_H = 16;
	const int BAR_W  = 20;
	const int PAD_X  = 8;
	const int PAD_Y  = 14;

	modPanelFbo.begin();
	ofClear(0, 0, 0, 0);

	int x = PAD_X;
	int y = PAD_Y;

	ofSetColor(120, 120, 150);
	ofDrawBitmapString("  mod lfos --------------------------", x, y);
	y += LINE_H;

	for (int i = 0; i < N_MOD_LFOS; i++) {
		auto & lfo = modLFOs[i];
		string typeName = (lfo.type >= 0 && lfo.type < 5) ? typeNames[lfo.type] : "?";

		string bar = "[";
		int barPos = (int)(lfo.value * (BAR_W - 1));
		for (int b = 0; b < BAR_W; b++) bar += (b == barPos ? "|" : ".");
		bar += "]";

		string line = "  LFO" + ofToString(i) + " " + typeName;
		while ((int)line.size() < 16) line += " ";
		line += " r:" + ofToString(lfo.rate, 2) + " v:" + ofToString(lfo.value, 3) + " " + bar;

		ofSetColor(180);
		ofDrawBitmapString(line, x, y);
		y += LINE_H;
	}

	y += 4;
	y += 4;
	ofSetColor(120, 120, 150);
	ofDrawBitmapString("  osc inputs ------------------------", x, y);
	y += LINE_H;

	{
		auto & cp = settings["presets"][currentPreset];
		auto inputs = cp.value("oscInputs", ofJson::array());
		if (inputs.empty()) {
			ofSetColor(100);
			ofDrawBitmapString("  (none)", x, y);
			y += LINE_H;
		} else {
			for (auto & inp : inputs) {
				string addr = inp.value("address", "");
				float  val  = oscInputValues.count(addr) ? oscInputValues.at(addr) : 0.f;
				string bar  = "[";
				int    bp   = (int)(ofClamp(val, 0.f, 1.f) * (BAR_W - 1));
				for (int b = 0; b < BAR_W; b++) bar += (b == bp ? "|" : ".");
				bar += "]";
				string line = "  " + addr;
				while ((int)line.size() < 24) line += " ";
				line += " v:" + ofToString(val, 3) + " " + bar;
				ofSetColor(100, 200, 180);
				ofDrawBitmapString(line, x, y);
				y += LINE_H;
			}
		}
	}

	y += 4;
	ofSetColor(120, 120, 150);
	ofDrawBitmapString("  mod routes ------------------------", x, y);
	y += LINE_H;

	if (modRoutes.empty()) {
		ofSetColor(100);
		ofDrawBitmapString("  (none)", x, y);
	} else {
		for (auto & route : modRoutes) {
			float srcVal = route.oscAddress.empty()
				? ((route.lfo >= 0 && route.lfo < N_MOD_LFOS) ? modLFOs[route.lfo].value : 0.f)
				: (oscInputValues.count(route.oscAddress) ? oscInputValues.at(route.oscAddress) : 0.f);
			float base   = getUiParamValue(route.target);
			float result = route.multiply
				? base * srcVal
				: base + (srcVal - 0.5f) * 2.f * route.depth;

			string srcStr  = route.oscAddress.empty() ? "LFO" + ofToString(route.lfo) : route.oscAddress;
			string modeStr = route.multiply ? "mul" : ("add d:" + ofToString(route.depth, 2));
			string line = "  " + srcStr + " [" + modeStr + "] -> " + route.target;
			while ((int)line.size() < 38) line += " ";
			line += "  eff:" + ofToString(result, 3);

			ofSetColor(200, 180, 100);
			ofDrawBitmapString(line, x, y);
			y += LINE_H;
		}
	}

	modPanelFbo.end();

	ofSetColor(255);
	float panelY = guiKbPosition.y + guiFbo.getHeight() * 2.f + 20.f;
	modPanelFbo.draw(guiKbPosition.x, panelY, modPanelFbo.getWidth() * 2, modPanelFbo.getHeight() * 2);
}

void ofApp::drawGui() {
	if (!settings.contains("ui")) return;

	const int BAR_W  = 24;
	const int LINE_H = 16;
	const int NAME_W = 18;
	const int PAD_X  = 8;
	const int PAD_Y  = 14; // bitmap string baseline

	// render text into FBO at 1x
	guiFbo.begin();
	ofClear(0, 0, 0, 0);

	int x = PAD_X;
	int y = PAD_Y;
	int selectIdx = 0;


	for (auto & elem : settings["ui"]) {
		string name = elem.value("name", "");
		string type = elem.value("type", "");

		if (type == "border") {
			string header = "  " + name + " ";
			while ((int)header.size() < 38) header += "-";
			ofSetColor(120, 120, 150);
			ofDrawBitmapString(header, x, y);
		} else if (type == "preset") {
			bool selected = (selectIdx == uiCursor);
			string namePad = name;
			while ((int)namePad.size() < NAME_W) namePad += " ";
			string val = "< " + currentPreset + " >";
			string line = (selected ? "> " : "  ") + namePad + ": " + val;
			ofSetColor(selected ? ofColor(255, 220, 50) : ofColor(180));
			ofDrawBitmapString(line, x, y);
			selectIdx++;
		} else {
			bool   selected = (selectIdx == uiCursor);
			float  base     = getUiParamValue(name);
			bool   modded   = effParams.count(name) > 0;
			float  val      = modded ? effParams.at(name) : base;
			float  minV     = elem.value("min", 0.f);
			float  maxV     = elem.value("max", 1.f);
			float  t        = (maxV > minV) ? ofClamp((val - minV) / (maxV - minV), 0.f, 1.f) : 0.f;
			float  tBase    = (maxV > minV) ? ofClamp((base - minV) / (maxV - minV), 0.f, 1.f) : 0.f;
			int    barPos   = (int)(t * (BAR_W - 1));
			int    basePos  = (int)(tBase * (BAR_W - 1));

			string bar = "[";
			for (int i = 0; i < BAR_W; i++) {
				if (modded && i == basePos && i != barPos)
					bar += "o";       // base position marker
				else if (i == barPos)
					bar += "|";       // effective position
				else
					bar += ".";
			}
			bar += "]";

			string valStr = (type == "int") ?
				ofToString((int)round(val)) :
				ofToString(val, 3);
			string rangeMin = (type == "int") ?
				ofToString((int)minV) :
				ofToString(minV, 1);
			string rangeMax = (type == "int") ?
				ofToString((int)maxV) :
				ofToString(maxV, 1);

			if (rangeMin.length() < 2) rangeMin = " " + rangeMin;
			if (rangeMin.length() < 3) rangeMin = " " + rangeMin;

			string namePad = name;
			while ((int)namePad.size() < NAME_W) namePad += " ";
			while ((int)valStr.size()  < 8)      valStr  += " ";

			string line = (selected ? "> " : "  ") + namePad + ": " + valStr + " " + rangeMin + " " + bar + " " + rangeMax;

			ofColor col = selected ? ofColor(255, 220, 50) : (modded ? ofColor(100, 210, 255) : ofColor(180));
			ofSetColor(col);
			ofDrawBitmapString(line, x, y);
			selectIdx++;
		}
		y += LINE_H;
	}

	auto & vals = settings["presets"][currentPreset];
	float freqRatio_  = vals.value("strobeRatio",     1.0f);
	float strobeFreq_ = (float)targetFrequency * freqRatio_;
	float periodMs_   = (strobeFreq_ > 0.01f) ? 1000.0f / strobeFreq_ : 0.f;
	float onOffRatio_ = vals.value("strobeDutyRatio", 0.5f);
	ofDrawBitmapString("- STATS ---------------------",x,y);
	y += LINE_H;
	ofDrawBitmapString("Strobe freq  : " + ofToString(strobeFreq_, 2) + " Hz",x,y);
	y += LINE_H;
	ofDrawBitmapString("Strobe period: " + ofToString(periodMs_, 2) + " ms  on:" + ofToString(periodMs_ * onOffRatio_, 2) + " off:" + ofToString(periodMs_ * (1.f - onOffRatio_), 2),x,y);

	guiFbo.end();

	// blit at 2x — single quad, no per-character cost
	ofSetColor(255);
	guiFbo.draw(guiKbPosition.x, guiKbPosition.y, guiFbo.getWidth() * 2, guiFbo.getHeight() * 2);
}

//--------------------------------------------------------------
float ofApp::getUiParamValue(const string & name) {
	if (name == "volumeL")         return volumeL;
	if (name == "volumeR")         return volumeR;
	if (name == "targetFrequency") return targetFrequency;
	if (name == "phaseOffset")     return phaseOffset;
	if (name == "waveformL")       return waveformL;
	if (name == "waveformR")       return waveformR;
	// JSON-backed params
	if (settings.contains("presets") && settings["presets"].contains(currentPreset)) {
		auto & v = settings["presets"][currentPreset][name];
		if (v.is_number_integer()) return (float)v.get<int>();
		if (v.is_number_float())   return v.get<float>();
		if (v.is_boolean())        return v.get<bool>() ? 1.f : 0.f;
	}
	return 0.f;
}

//--------------------------------------------------------------
void ofApp::setUiParamValue(const string & name, float val) {
	// audio thread params — clamp via ofParameter bounds
	if (name == "volumeL")         { volumeL         = ofClamp(val, volumeL.getMin(),        volumeL.getMax());        return; }
	if (name == "volumeR")         { volumeR         = ofClamp(val, volumeR.getMin(),        volumeR.getMax());        return; }
	if (name == "targetFrequency") { targetFrequency = ofClamp(val, targetFrequency.getMin(),targetFrequency.getMax());return; }
	if (name == "phaseOffset")     { phaseOffset     = ofClamp(val, phaseOffset.getMin(),    phaseOffset.getMax());    return; }
	if (name == "waveformL")       { waveformL       = ofClamp((int)round(val), waveformL.getMin(), waveformL.getMax()); return; }
	if (name == "waveformR")       { waveformR       = ofClamp((int)round(val), waveformR.getMin(), waveformR.getMax()); return; }

	//Todo -> target frequency -> reset strobe on/off

	// JSON-backed params — clamp via ui metadata, write to settings, set dirty flags
	float minV = 0.f, maxV = 1.f;
	string type = "float";
	if (settings.contains("ui")) {
		for (auto & elem : settings["ui"]) {
			if (elem.value("name", "") == name) {
				minV = elem.value("min", 0.f);
				maxV = elem.value("max", 1.f);
				type = elem.value("type", "float");
				break;
			}
		}
	}
	float clamped = ofClamp(val, minV, maxV);
	auto & p = settings["presets"][currentPreset];
	p[name] = (type == "int") ? ofJson((int)round(clamped)) : ofJson(clamped);

}

//--------------------------------------------------------------
int ofApp::countSelectableUiItems() {
	if (!settings.contains("ui")) return 0;
	int n = 0;
	for (auto & elem : settings["ui"])
		if (elem.value("type", "") != "border") n++;
	return n;
}

//--------------------------------------------------------------
string ofApp::getSelectableUiName(int idx) {
	if (!settings.contains("ui")) return "";
	int i = 0;
	for (auto & elem : settings["ui"]) {
		if (elem.value("type", "") != "border") {
			if (i == idx) return elem.value("name", "");
			i++;
		}
	}
	return "";
}

//--------------------------------------------------------------
void ofApp::saveSettings() {
	// sync audio-thread ofParameters back into the live settings JSON, then save
	auto & p = settings["presets"][currentPreset];
	p["volumeL"]         = (float)volumeL;
	p["volumeR"]         = (float)volumeR;
	p["targetFrequency"] = (float)targetFrequency;
	p["phaseOffset"]     = (float)phaseOffset;
	p["waveformL"]       = (int)waveformL;
	p["waveformR"]       = (int)waveformR;
	// all other params already live in settings["presets"][currentPreset]
	ofSaveJson("settings.json", settings);
}

//--------------------------------------------------------------
void ofApp::loadSettings() {
	if (!ofFile::doesFileExist("settings.json")) return;
	settings = ofLoadJson("settings.json");
	if (!settings.contains("presets") || !settings["presets"].contains("default")) return;
	auto & p = settings["presets"]["default"];

	auto getF = [&](const string & k, float def) { return p.contains(k) ? p[k].get<float>() : def; };
	auto getI = [&](const string & k, int   def) { return p.contains(k) ? p[k].get<int>()   : def; };

	// only ofParameter values need explicit sync — JSON-backed params are already in settings
	volumeL         = getF("volumeL",         0.1f);
	volumeR         = getF("volumeR",         0.1f);
	targetFrequency = getF("targetFrequency", 0.0f);
	phaseOffset     = getF("phaseOffset",     PI * 0.5f);
	waveformL       = getI("waveformL",       0);
	waveformR       = getI("waveformR",       0);
}

//--------------------------------------------------------------
void ofApp::loadPreset(const string & name) {
	if (!settings.contains("presets") || !settings["presets"].contains(name)) return;
	currentPreset = name;
	auto & p = settings["presets"][name];

	auto getF = [&](const string & k, float def) { return p.contains(k) ? p[k].get<float>() : def; };
	auto getI = [&](const string & k, int   def) { return p.contains(k) ? p[k].get<int>()   : def; };

	volumeL         = getF("volumeL",         0.1f);
	volumeR         = getF("volumeR",         0.1f);
	targetFrequency = getF("targetFrequency", 0.0f);
	phaseOffset     = getF("phaseOffset",     PI * 0.5f);
	waveformL       = getI("waveformL",       0);
	waveformR       = getI("waveformR",       0);

	// next sendStrobeState() call will push the new preset values automatically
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
