#include "ofApp.h"

const float ofApp::OSC_CMD_INTERVAL = 0.05f; // 50 ms — ~20 Hz max rate

//--------------------------------------------------------------
void ofApp::setup() {

    ofSetFrameRate(120);

	ofBackground(34, 34, 34);

	int bufferSize = 512;
	sampleRate = 44100;
	phase = 0;
	phaseAdder = 0.0f;
	phaseAdderTarget = 0.0f;
	isWhite = false;
	lastToggleTime = ofGetElapsedTimef();

	lAudio.assign(bufferSize, 0.0);
	rAudio.assign(bufferSize, 0.0);

	volumeL.set("volume L", 0.1f, 0.0f, 1.0f);
	volumeR.set("volume R", 0.1f, 0.0f, 1.0f);
	waveformL.set("waveform L", 0, 0, 4);
	waveformR.set("waveform R", 0, 0, 4);
	phaseOffset.set("L/R phase", PI * 0.5, 0.0f, glm::two_pi<float>());
	targetFrequency.set("frequency", 0.0f, 0.0f, 50.0f);

	// init JSON defaults for params stored directly in settings
	auto & sp = settings["presets"]["default"];
	if (!sp.contains("isStrobe"))         sp["isStrobe"]         = false;
	if (!sp.contains("strobeFrequency"))  sp["strobeFrequency"]  = 10;
	if (!sp.contains("strobeRatio"))      sp["strobeRatio"]      = 0.5f;
	if (!sp.contains("strobeOnMs"))       sp["strobeOnMs"]       = 10;
	if (!sp.contains("strobeOffMs"))      sp["strobeOffMs"]      = 90;
	if (!sp.contains("strobePhaseMs"))    sp["strobePhaseMs"]    = 0;
	if (!sp.contains("strobeColorR"))     sp["strobeColorR"]     = 255;
	if (!sp.contains("strobeColorG"))     sp["strobeColorG"]     = 255;
	if (!sp.contains("strobeColorB"))     sp["strobeColorB"]     = 255;
	if (!sp.contains("strobeBrightness")) sp["strobeBrightness"] = 200;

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

	loadSettings();
	connectOsc();
}

//--------------------------------------------------------------
void ofApp::update() {
    ofSetWindowTitle(ofToString(ofGetFrameRate()));
    flushOscCmds();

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
}

//--------------------------------------------------------------
void ofApp::updateStrobe(ofEventArgs & args) {
	auto & p = settings["presets"][currentPreset];
	float freq  = p.value("strobeFrequency", 10);
	float ratio = p.value("strobeRatio",     0.5f);

	float now = ofGetElapsedTimef();
	float halfPeriod = 1.0f / (2.0f * freq);
	float tx = halfPeriod * (isWhite ? 1.0f - ratio : ratio);

	if (now - lastToggleTime >= tx) {
		isWhite = !isWhite;
		lastToggleTime = now;
		if (isWhite) color = (color + 1) % 2;
	}
}

//--------------------------------------------------------------
void ofApp::drawStrobe(ofEventArgs & args) {
	if (settings["presets"][currentPreset].value("isStrobe", false)) {
		if (isWhite) ofClear(0, 255, 0);
		else         ofClear(0);
	}


	//ofSetColor(0);
	//ofDrawCircle(ofGetWidth()*0.5,sin(ofGetElapsedTimeMillis()*0.04)*ofGetHeight(),500);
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
}

//--------------------------------------------------------------
void ofApp::mouseDragged(int x, int y, int button) {
	int maxH = waveVisDimensions.y * 0.25 - 5;
	bool moved = false;
	for (int c = 0; c < 2; c++)
		for (int i = 0; i < N_BEZIER_PTS; i++) {
			auto & p = bezierPts[c][i];
			if (p.bBeingDragged) {
				float clampedY = ofClamp(y, bezierCenterY[c] - maxH + waveVisPosition.y, bezierCenterY[c] + maxH + +waveVisPosition.y);
				if (i == 0) {
					p.pos.y = clampedY - waveVisPosition.y; // x fixed, y only
					bezierPts[c][4].pos.y = clampedY - waveVisPosition.y; // right endpoint mirrors left y
				} else {
					p.pos = { (float)x - waveVisPosition.x, clampedY - waveVisPosition.y };
				}
				moved = true;
			}
		}
	if (moved) rebuildBezierLines();
}

//--------------------------------------------------------------
void ofApp::mousePressed(int x, int y, int button) {
	bool hitPoint = false;
	for (int c = 0; c < 2; c++)
		for (int i = 0; i < N_BEZIER_PTS; i++) {
			if (i == 4) continue; // pts[4] always mirrors pts[0], not independently draggable
			auto & p = bezierPts[c][i];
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
	float vL = volumeL, vR = volumeR;
	float offset = phaseOffset;
	phaseAdder = 0.95f * phaseAdder + 0.05f * phaseAdderTarget;

	// precompute right-channel index offset from phase offset
	int offsetIdx = (int)(offset / glm::two_pi<float>() * WAVE_TABLE_SIZE);

	for (size_t i = 0; i < buffer.getNumFrames(); i++) {
		phase += phaseAdder;
		while (phase > glm::two_pi<float>())
			phase -= glm::two_pi<float>();

		int idx = (int)(phase / glm::two_pi<float>() * WAVE_TABLE_SIZE) % WAVE_TABLE_SIZE;
		int idxR = (idx + offsetIdx + WAVE_TABLE_SIZE) % WAVE_TABLE_SIZE;

		lAudio[i] = buffer[i * buffer.getNumChannels()] = waveTable[0][idx] * vL;
		rAudio[i] = buffer[i * buffer.getNumChannels() + 1] = waveTable[1][idxR] * vR;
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
void ofApp::connectOsc() {
	string ip   = settings.value("/strobe/ip"_json_pointer,   string("127.0.0.1"));
	int    port = settings.value("/strobe/port"_json_pointer, 1234);
	if (ip.empty()) ip = "127.0.0.1";
	oscSender.setup(ip, port);
	oscConnected = true;
}

//--------------------------------------------------------------
void ofApp::sendOscMsg(const string & address, vector<int> args) {
	if (!oscConnected) return;
	ofxOscMessage m;
	m.setAddress(address);
	for (int a : args) m.addIntArg(a);
	oscSender.sendMessage(m, false);
}

//--------------------------------------------------------------
// Called every update(). Sends all dirty params at most once per OSC_CMD_INTERVAL.
void ofApp::flushOscCmds() {
	if (!oscConnected) return;
	float now = ofGetElapsedTimef();
	if (now - lastOscCmdTime < OSC_CMD_INTERVAL) return;
	lastOscCmdTime = now;

	auto & p = settings["presets"][currentPreset];
	if (dirtyOn)     { sendOscMsg("/strobe/on",     {p.value("strobeOnMs",      10)}); dirtyOn    = false; }
	if (dirtyOff)    { sendOscMsg("/strobe/off",    {p.value("strobeOffMs",     90)}); dirtyOff   = false; }
	if (dirtyPhase)  { sendOscMsg("/strobe/phase",  {p.value("strobePhaseMs",    0)}); dirtyPhase = false; }
	if (dirtyColor)  { sendOscMsg("/strobe/color",  {p.value("strobeColorR",   255),
	                                                 p.value("strobeColorG",   255),
	                                                 p.value("strobeColorB",   255)}); dirtyColor = false; }
	if (dirtyBright) { sendOscMsg("/strobe/bright", {p.value("strobeBrightness",200)}); dirtyBright = false; }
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
			float  val      = getUiParamValue(name);
			float  minV     = elem.value("min", 0.f);
			float  maxV     = elem.value("max", 1.f);
			float  t        = (maxV > minV) ? ofClamp((val - minV) / (maxV - minV), 0.f, 1.f) : 0.f;
			int    barPos   = (int)(t * (BAR_W - 1));

			string bar = "[";
			for (int i = 0; i < BAR_W; i++) bar += (i == barPos ? "|" : ".");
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

			ofSetColor(selected ? ofColor(255, 220, 50) : ofColor(180));
			ofDrawBitmapString(line, x, y);
			selectIdx++;
		}
		y += LINE_H;
	}

	auto vals = settings["presets"][currentPreset];
	int strobeLength = vals["strobeOnMs"].get<int>() + vals["strobeOffMs"].get<int>();

	float strobeRatio = (1000.0f/targetFrequency)/strobeLength;
	ofDrawBitmapString("- STATS ---------------------",x,y);
	y += LINE_H;
	ofDrawBitmapString("Strobe length : " + ofToString(strobeLength),x,y);
	y += LINE_H;
	ofDrawBitmapString("Strobes per wave : " + ofToString(strobeRatio),x,y);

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

	if (name == "strobeOnMs")                                          dirtyOn    = true;
	if (name == "strobeOffMs")                                         dirtyOff   = true;
	if (name == "strobePhaseMs")                                       dirtyPhase = true;
	if (name == "strobeColorR" || name == "strobeColorG" || name == "strobeColorB") dirtyColor = true;
	if (name == "strobeBrightness")                                    dirtyBright = true;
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

	// mark all OSC params dirty so device gets resynced
	dirtyOn = dirtyOff = dirtyPhase = dirtyColor = dirtyBright = true;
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
