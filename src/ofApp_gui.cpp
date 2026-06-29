#include "ofApp.h"

//--------------------------------------------------------------
// Rebuilds the Lissajous FBO whenever waveform or ratio parameters change.
// Draws N cycles stepping R phase at freqMultiplierR per L sample, so the
// correct ratio is shown regardless of whether it is an integer or not.
// Semi-transparent lines accumulate into a density/persistence pattern.
void ofApp::rebuildLissajousFbo() {
	float curFreqMult = freqMultiplierR;
	float curPhaseOff = (float)phaseOffset;
	int   curWfL      = (int)waveformL;
	int   curWfR      = (int)waveformR;

	if (curFreqMult == lissajousPrevFreqMult &&
	    curPhaseOff == lissajousPrevPhaseOff &&
	    curWfL      == lissajousPrevWfL      &&
	    curWfR      == lissajousPrevWfR) return;

	lissajousPrevFreqMult = curFreqMult;
	lissajousPrevPhaseOff = curPhaseOff;
	lissajousPrevWfL      = curWfL;
	lissajousPrevWfR      = curWfR;

	const int   sz        = lissajousFbo.getWidth();
	const int   r         = sz / 2 - 4;         // drawing radius with small margin
	const int   offsetIdx = (int)(curPhaseOff / glm::two_pi<float>() * WAVE_TABLE_SIZE);
	const int   N_CYCLES  = 32;                  // L cycles to trace

	lissajousFbo.begin();
	ofClear(0, 0, 0, 255);
	ofPushMatrix();
	ofTranslate(sz / 2, sz / 2);
	ofSetLineWidth(1);
	ofNoFill();
	ofSetColor(255, 255, 255, 70);

	float rPhase = (float)offsetIdx;
	for (int i = 1; i < N_CYCLES * WAVE_TABLE_SIZE; i++) {
		int lIdx0 = (i - 1) % WAVE_TABLE_SIZE;
		int lIdx1 = i       % WAVE_TABLE_SIZE;
		int rIdx0 = (int)(rPhase)              % WAVE_TABLE_SIZE;
		rPhase   += curFreqMult;
		int rIdx1 = (int)(rPhase)              % WAVE_TABLE_SIZE;

		float x0 = waveTable[0][lIdx0] * r;
		float y0 = waveTable[1][rIdx0] * r;
		float x1 = waveTable[0][lIdx1] * r;
		float y1 = waveTable[1][rIdx1] * r;
		ofDrawLine(x0, y0, x1, y1);
	}

	ofPopMatrix();
	lissajousFbo.end();
}

//--------------------------------------------------------------
// Lissajous with envelope — same X/Y waveform view as rebuildLissajousFbo but each
// sample is also scaled by the volume envelope at that point in time.
// Covers one full envelope loop period so the entire amplitude trajectory is visible.
// Called every frame (no FBO caching) since the envelope changes continuously.
void ofApp::drawEnvelopeLissajous() {
	auto & vp = settings["presets"][currentPreset];

	const int   N = 512;
	const float r = waveVisDimensions.y * 0.5f - 4.f;
	const float halfH = VOL_BEZIER_H * 0.5f - 5.f;

	float loopSecL = max(0.01f, vp.value("volLoopSecL", 4.f));
	float loopSecR = max(0.01f, vp.value("volLoopSecR", 4.f));
	float freq     = max(0.f, (float)targetFrequency);
	// show only a short window: 4 audio cycles, or 0.5 s when freq = 0
	float totalSec = freq > 0.f ? 4.f / freq : 0.5f;
	float fMulR    = freqMultiplierR;
	int   offIdx   = (int)((float)phaseOffset / glm::two_pi<float>() * WAVE_TABLE_SIZE);

	// envelope value for channel c at loop phase t ∈ [0,1]
	// bezier case reads from volBezierLUT — rebuilt only when bezier points change
	auto envAt = [&](int c, float t) -> float {
		int   wf   = vp.value(c == 0 ? "volWaveformL" : "volWaveformR", 3);
		string eMinKey = c == 0 ? "volEnvMinL" : "volEnvMinR";
		string eMaxKey = c == 0 ? "volEnvMaxL" : "volEnvMaxR";
		float eMin = effParams.count(eMinKey) ? effParams.at(eMinKey) : vp.value(eMinKey, 0.f);
		float eMax = effParams.count(eMaxKey) ? effParams.at(eMaxKey) : vp.value(eMaxKey, 1.f);
		float raw  = 1.f;
		switch (wf) {
		case 0: raw = volumeModulatorStaticVal[c]; break;
		case 1: raw = 0.5f + 0.5f * sinf(t * glm::two_pi<float>()); break;
		case 2: raw = t < 0.5f ? 1.f : 0.f; break;
		case 3: raw = t; break;
		case 4: raw = volBezierLUT[c][(int)(t * VOL_BEZIER_LUT_N) % VOL_BEZIER_LUT_N]; break;
		case 5: raw = 1.f - fabsf(t * 2.f - 1.f); break;
		}
		return ofMap(raw, 0.f, 1.f, eMin, eMax);
	};

	// X/Y position at display sample i, starting from current envelope phase
	auto sampleAt = [&](int i) -> glm::vec2 {
		float t_sec  = (float)i / N * totalSec;
		float tL     = fmod(volLoopPhase[0] + t_sec / loopSecL, 1.f);
		float tR     = fmod(volLoopPhase[1] + t_sec / loopSecR, 1.f);
		float audioT = t_sec * freq;
		int lIdx = (int)(audioT * WAVE_TABLE_SIZE) % WAVE_TABLE_SIZE;
		int rIdx = ((int)(audioT * WAVE_TABLE_SIZE * fMulR) + offIdx + WAVE_TABLE_SIZE * 1000) % WAVE_TABLE_SIZE;
		return {
			waveTable[0][lIdx] * (float)volumeL * envAt(0, tL) * r,
			waveTable[1][rIdx] * (float)volumeR * envAt(1, tR) * r
		};
	};

	ofSetLineWidth(1);
	ofNoFill();
	ofSetColor(150, 220, 150, 160);
	for (int i = 1; i < N; i++) {
		auto p0 = sampleAt(i - 1);
		auto p1 = sampleAt(i);
		ofDrawLine(p0.x, p0.y, p1.x, p1.y);
	}

	// current position dot
	auto curr = sampleAt(0);
	ofSetColor(255, 220, 50);
	ofFill();
	ofDrawCircle(curr.x, curr.y, 4);
	ofNoFill();
}

//--------------------------------------------------------------
// Draws the audio waveform amplitude-modulated by the volume envelope over one full
// envelope loop period.  x-axis = time within the loop, y-axis = waveform × envelope.
// This lets you see the interaction of the two curves in a single strip.
void ofApp::drawCombinedCurve(int c) {
	auto & vp  = settings["presets"][currentPreset];
	float wWave = waveVisDimensions.x - waveVisDimensions.y;

	// position the strip below both vol envelope strips
	const float stripH = 80.f;
	const float gapY   = volBezierCenterY[1] + VOL_BEZIER_H * 0.5f + 15.f;
	const float stripY = gapY + c * (stripH + 10.f);
	const float midY   = stripY + stripH * 0.5f;

	// read preset params
	const string wfKey     = c == 0 ? "volWaveformL" : "volWaveformR";
	const string loopKey   = c == 0 ? "volLoopSecL"  : "volLoopSecR";
	const string minKey    = c == 0 ? "volEnvMinL"   : "volEnvMinR";
	const string maxKey    = c == 0 ? "volEnvMaxL"   : "volEnvMaxR";
	int   wf      = vp.value(wfKey,   3);
	float loopSec = vp.value(loopKey, 4.f);
	float envMin  = vp.value(minKey,  0.f);
	float envMax  = vp.value(maxKey,  1.f);
	float freq    = targetFrequency;
	float volume  = c == 0 ? (float)volumeL : (float)volumeR;
	float halfH   = VOL_BEZIER_H * 0.5f - 5.f;

	// returns envelope value in [envMin, envMax] for a loop position t in [0,1]
	auto envelopeSample = [&](float t) -> float {
		float raw = 1.f;
		switch (wf) {
		case 0: raw = volumeModulatorStaticVal[c]; break;
		case 1: raw = 0.5f + 0.5f * sinf(t * glm::two_pi<float>()); break;
		case 2: raw = (t < 0.5f) ? 1.f : 0.f; break;
		case 3: raw = t; break;
		case 4: raw = volBezierLUT[c][(int)(t * VOL_BEZIER_LUT_N) % VOL_BEZIER_LUT_N]; break;
		case 5: raw = 1.f - fabsf(t * 2.f - 1.f); break;
		}
		return ofMap(raw, 0.f, 1.f, envMin, envMax);
	};

	// combined sample: waveform × envelope × volume
	auto combinedSample = [&](float t_loop) -> float {
		float env       = envelopeSample(t_loop);
		float t_audio   = fmod(t_loop * loopSec * freq, 1.f);
		int   idx       = (int)(t_audio * WAVE_TABLE_SIZE) % WAVE_TABLE_SIZE;
		return waveTable[c][idx] * volume * env;
	};

	// frame
	ofSetColor(200);
	ofNoFill();
	ofDrawRectangle(0, stripY, wWave, stripH);

	// label
	ofSetColor(150);
	ofDrawBitmapString(c == 0 ? "L combined" : "R combined", 4, stripY + 12);

	// playhead
	ofSetColor(120);
	ofDrawRectangle(volLoopPhase[c] * wWave, stripY, 1, stripH);

	// dim envelope outline as reference
	ofSetColor(255, 200, 50, 60);
	for (int x = 1; x < (int)wWave; x++) {
		float t0  = (float)(x - 1) / wWave;
		float t1  = (float)x        / wWave;
		float ey0 = ofMap(envelopeSample(t0), -1.f, 1.f, midY + stripH * 0.45f, midY - stripH * 0.45f);
		float ey1 = ofMap(envelopeSample(t1), -1.f, 1.f, midY + stripH * 0.45f, midY - stripH * 0.45f);
		ofDrawLine(x - 1, ey0, x, ey1);
	}

	// combined curve
	ofColor col = c == 0 ? ofColor(100, 200, 255) : ofColor(255, 150, 100);
	ofSetColor(col);
	for (int x = 1; x < (int)wWave; x++) {
		float t0 = (float)(x - 1) / wWave;
		float t1 = (float)x        / wWave;
		float y0 = midY - combinedSample(t0) * stripH * 0.45f;
		float y1 = midY - combinedSample(t1) * stripH * 0.45f;
		ofDrawLine(x - 1, y0, x, y1);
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
				string addr   = inp.value("address", "");
				int    argIdx = inp.value("argIndex", 0);
				float  outMin = inp.value("outMin", 0.f);
				float  outMax = inp.value("outMax", 1.f);
				string key    = addr + "#" + ofToString(argIdx);
				float  val    = oscInputValues.count(key) ? oscInputValues.at(key) : 0.f;
				string bar    = "[";
				float  t      = (outMax != outMin) ? ofClamp((val - outMin) / (outMax - outMin), 0.f, 1.f) : 0.f;
				int    bp     = (int)(t * (BAR_W - 1));
				for (int b = 0; b < BAR_W; b++) bar += (b == bp ? "|" : ".");
				bar += "]";
				// shorten address for display — keep last two path segments
				string label = addr;
				size_t sl = addr.rfind('/', addr.size() - 1);
				if (sl != string::npos) sl = addr.rfind('/', sl - 1);
				if (sl != string::npos) label = ".." + addr.substr(sl);
				if (argIdx > 0) label += "[" + ofToString(argIdx) + "]";
				string line = "  " + label;
				while ((int)line.size() < 26) line += " ";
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
			string oscKey = route.oscAddress + "#" + ofToString(route.oscArgIndex);
			float srcVal = route.oscAddress.empty()
				? ((route.lfo >= 0 && route.lfo < N_MOD_LFOS) ? modLFOs[route.lfo].value : 0.f)
				: (oscInputValues.count(oscKey) ? oscInputValues.at(oscKey) : 0.f);
			float base   = getUiParamValue(route.target);
			float delta  = route.multiply
				? base * srcVal - base
				: (srcVal - 0.5f) * 2.f * route.depth;

			string srcStr = route.oscAddress.empty()
				? "LFO" + ofToString(route.lfo)
				: route.oscAddress + "[" + ofToString(route.oscArgIndex) + "]";
			string modeStr = route.multiply ? "mul" : ("add d:" + ofToString(route.depth, 2));
			string deltaStr = (delta >= 0 ? "+" : "") + ofToString(delta, 3);
			string line = "  " + srcStr + " [" + modeStr + "] -> " + route.target;
			while ((int)line.size() < 38) line += " ";
			line += "  d:" + deltaStr;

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

//--------------------------------------------------------------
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
	auto effOrGui = [&](const string & key, float def) -> float {
		return effParams.count(key) ? effParams.at(key) : vals.value(key, def);
	};
	float freqRatio_  = effOrGui("strobeRatio",     1.0f);
	float strobeFreq_ = (float)targetFrequency * freqRatio_;
	float periodMs_   = (strobeFreq_ > 0.01f) ? 1000.0f / strobeFreq_ : 0.f;
	float onOffRatio_ = ofClamp(effOrGui("strobeDutyRatio", 0.5f), 0.01f, 0.99f);
	int   periodUs_   = (strobeFreq_ > 0.01f) ? (int)(1000000.f / strobeFreq_) : 100000;
	int   onUs_       = (int)(periodUs_ * onOffRatio_);
	ofDrawBitmapString("- STATS ---------------------",x,y);
	y += LINE_H;
	ofDrawBitmapString("Strobe freq  : " + ofToString(strobeFreq_, 2) + " Hz  ratio:" + ofToString(freqRatio_, 3),x,y);
	y += LINE_H;
	ofDrawBitmapString("on:" + ofToString(onUs_) + "us  off:" + ofToString(periodUs_ - onUs_) + "us  period:" + ofToString(periodMs_, 1) + "ms",x,y);
	y += LINE_H;
	ofDrawBitmapString("-----------------------------------------------------------",x,y);
	y += LINE_H;
	// stress — show threshold if a stress transition is configured
	{
		auto & vp = settings["presets"][currentPreset];
		string stressStr = "stress:" + ofToString(stress, 2);
		float stressThresh = -1.f;
		float timeDur = -1.f;
		for (auto & tr : vp.value("transitions", ofJson::array())) {
			if (tr.value("condition", "") == "stress")
				stressThresh = tr.value("threshold", -1.f);
			if (tr.value("condition", "") == "time")
				timeDur = tr.value("duration", -1.f);
		}
		if (stressThresh >= 0.f)
			stressStr += " / " + ofToString(stressThresh, 1);
		ofDrawBitmapString(stressStr, x, y);
		y += LINE_H;

		// time transition progress
		if (timeDur > 0.f) {
			float elapsed = ofGetElapsedTimef() - presetEnterTime;
			ofDrawBitmapString("time: " + ofToString(elapsed, 1) + " / " + ofToString(timeDur, 1) + " s", x, y);
			y += LINE_H;
		}
	}
	ofDrawBitmapString("volFreqMul:" + ofToString(volumeFrequencyMultiplier, 3),x,y);
	y += LINE_H;
	ofDrawBitmapString("occupation:" + ofToString(leapOccupation, 3),x,y);
	y += LINE_H;
	ofDrawBitmapString("activity:" + ofToString(activity, 3),x,y);

	guiFbo.end();

	// blit at 2x — single quad, no per-character cost
	ofSetColor(255);
	guiFbo.draw(guiKbPosition.x, guiKbPosition.y, guiFbo.getWidth() * 2, guiFbo.getHeight() * 2);
}

//--------------------------------------------------------------
// Two spatial views of blob positions.
// Top-down: height (along line) × dist·sin(angle)  (horizontal offset)
// Side:     height (along line) × dist·cos(angle)  (vertical height from line)
//
// Both views also show a bar for leapOccupation and leapActivity.
// Blobs are drawn as dots with index label.
// World-space range shown: ±BLOB_RANGE metres on each axis.
void ofApp::drawBlobViews() {
	const float S         = 500.f;   // view size in pixels (square)
	const float HALF      = S * 0.5f;
	const float RANGE     = 0.75f;    // world metres shown in each direction

	// Position: below the two Lissajous panels, centered on same x
	int rVis   = (int)(waveVisDimensions.y * 0.5f);
	float lissX = waveVisPosition.x + (waveVisDimensions.x - waveVisDimensions.y) + rVis + 10;
	float baseX = waveVisPosition.x; // - S * 0.5f;     // centre-align with lissajous
	// envelope Lissajous bottom = waveVisPosition.y + rVis*4 + 20
	float baseY = waveVisPosition.y + rVis * 4 + 100.f;

	const ofColor COL_GRID(60);
	const ofColor COL_FRAME(180);
	const ofColor COL_BLOB(255, 220, 50);
	const ofColor COL_BLOB_DIM(120, 100, 30);
	const ofColor COL_OCC(80, 180, 255);
	const ofColor COL_ACT(255, 120, 60);
	const ofColor COL_STRESS(200, 80, 220);
	// stress range for bar display — set to a reasonable max
	const float STRESS_MAX = 20.f;

	// ── draw one view ─────────────────────────────────────────────────────────
	// xRange is always symmetric [-xR, +xR]; yMin/yMax allow asymmetric Y (e.g. h≥0).
	auto drawView = [&](float cx, float cy, const string & title,
	                    float xR, float yMin, float yMax,
	                    std::function<float(const Blob &)> blobX,
	                    std::function<float(const Blob &)> blobY) {
		// pixel mappers for this view's world range
		auto px = [&](float w) { return ofMap(w, -xR,  xR,  -HALF, HALF); };
		auto py = [&](float w) { return ofMap(w, yMin, yMax,  HALF, -HALF); };

		ofPushMatrix();
		ofTranslate(cx + HALF, cy + HALF);

		// background
		ofSetColor(15);
		ofFill();
		ofDrawRectangle(-HALF, -HALF, S, S);

		// axes
		ofSetColor(COL_GRID);
		ofNoFill();
		ofDrawLine(0, -HALF, 0, HALF);          // vertical axis (x=0)
		ofDrawLine(-HALF, py(0), HALF, py(0));  // horizontal axis (y=0, may be at bottom)

		// grid lines every 0.5 m
		ofSetColor(35);
		for (float g = 0.5f; g <= xR; g += 0.5f) {
			float xp = px(g);
			ofDrawLine( xp, -HALF,  xp, HALF);
			ofDrawLine(-xp, -HALF, -xp, HALF);
		}
		for (float g = (yMin < 0 ? -floorf(-yMin / 0.5f) * 0.5f : 0.5f); g <= yMax; g += 0.5f) {
			if (g == 0.f) continue;
			float yp = py(g);
			ofDrawLine(-HALF, yp, HALF, yp);
		}

		// stats bars — occupation, activity, stress — along bottom edge with labels
		const float barH  = 8.f;
		const float barGap = 2.f;
		struct StatBar { const char* label; float val; float maxVal; ofColor col; };
		StatBar statBars[] = {
			{ "occ",    leapOccupation,            1.f,        COL_OCC    },
			{ "act",    activity,                  1.f,        COL_ACT    },
			{ "stress", stress,                    STRESS_MAX, COL_STRESS },
		};
		int nBars = 3;
		float barY = HALF - nBars * (barH + barGap);
		for (int si = 0; si < nBars; si++) {
			auto & sb = statBars[si];
			float fillW = ofClamp(sb.val / sb.maxVal, 0.f, 1.f) * S;
			// background track
			ofSetColor(30);
			ofFill();
			ofDrawRectangle(-HALF, barY, S, barH);
			// filled bar
			ofSetColor(sb.col, 180);
			ofDrawRectangle(-HALF, barY, fillW, barH);
			// label + value
			ofSetColor(sb.col, 220);
			ofDrawBitmapString(string(sb.label) + " " + ofToString(sb.val, 2),
			                   -HALF + 3, barY + barH - 1);
			barY += barH + barGap;
		}

		// blobs
		for (auto & blob : blobs) {
			float bx = px(blobX(blob));
			float by = py(blobY(blob));
			if (fabsf(bx) > HALF || fabsf(by) > HALF) continue;

			float alpha = ofMap(blob.speed, 0.f, 2.f, 80.f, 255.f, true);
			ofSetColor(COL_BLOB, (int)alpha);
			ofFill();
			ofDrawCircle(bx, by, 6.f);
			ofSetColor(COL_BLOB_DIM);
			ofNoFill();
			ofDrawCircle(bx, by, 6.f);
			ofSetColor(COL_BLOB);
			ofDrawBitmapString(ofToString(blob.index)
			    + " d:" + ofToString(blob.dist, 2)
			    + " a:" + ofToString(blob.angle, 1),
			    bx + 8, by + 4);
		}

		// frame + title
		ofSetColor(COL_FRAME);
		ofNoFill();
		ofDrawRectangle(-HALF, -HALF, S, S);
		ofDrawBitmapString(title, -HALF + 4, -HALF + 12);

		ofPopMatrix();
	};

	// Top-down view: polar cross-section — X = dist·sin(angle), Y = dist·cos(angle)
	// Symmetric on both axes.
	drawView(baseX, baseY, "top (dist/angle)", RANGE, -RANGE, RANGE,
		[](const Blob & b) { return b.dist * sinf(ofDegToRad(b.angle)); },
		[](const Blob & b) { return b.dist * cosf(ofDegToRad(b.angle)); });

	// Side view A: X = dist·sin(angle), Y = height
	drawView(baseX + S + 10.f, baseY, "side A (h / dist·sin)", RANGE,  RANGE, 0.f,
		[](const Blob & b) { return b.dist * sinf(ofDegToRad(b.angle)); },
		[](const Blob & b) { return b.height; });

	// Side view B: X = dist·cos(angle) (depth axis), Y = height
	drawView(baseX + (S + 10.f) * 2.f, baseY, "side B (h / dist·cos)", RANGE, RANGE, 0.f,
		[](const Blob & b) { return b.dist * cosf(ofDegToRad(b.angle)); },
		[](const Blob & b) { return b.height; });
}

//--------------------------------------------------------------
// Top-down polar view of lidar clusters.
// X = dist·sin(angle),  Y = dist·cos(angle)  (North = up, same convention as blob top view)
void ofApp::drawLidarView() {
	const float S     = 500.f;
	const float HALF  = S * 0.5f;
	const float RANGE = 5.0f;   // metres shown in each direction

	int   rVis  = (int)(waveVisDimensions.y * 0.5f);
	float baseX = waveVisPosition.x;
	float baseY = waveVisPosition.y + rVis * 4 + 100.f + S + 20.f;

	const ofColor COL_CLUSTER(100, 200, 255);
	const ofColor COL_CLUSTER_DIM(50, 100, 130);
	const ofColor COL_OCC(80, 180, 255);
	const ofColor COL_ACT(255, 120, 60);

	ofPushMatrix();
	ofTranslate(baseX + HALF, baseY + HALF);

	// background
	ofSetColor(15);
	ofFill();
	ofDrawRectangle(-HALF, -HALF, S, S);

	// concentric range rings + labels
	ofSetColor(35);
	ofNoFill();
	for (float r = 1.f; r <= RANGE; r += 1.f) {
		float rPx = ofMap(r, 0.f, RANGE, 0.f, HALF);
		ofDrawCircle(0, 0, rPx);
		ofSetColor(70);
		ofDrawBitmapString(ofToString((int)r) + "m", rPx + 2, -2);
		ofSetColor(35);
	}

	// spoke lines every 30°
	ofSetColor(35);
	for (int deg = 0; deg < 360; deg += 30) {
		float rad = ofDegToRad((float)deg);
		ofDrawLine(0, 0, sinf(rad) * HALF, -cosf(rad) * HALF);
	}

	// axes
	ofSetColor(60);
	ofDrawLine(0, -HALF, 0, HALF);
	ofDrawLine(-HALF, 0, HALF, 0);

	// stat bars — occupation and activity along bottom edge
	const float barH  = 8.f;
	const float barGap = 2.f;
	struct StatBar { const char * label; float val; ofColor col; };
	StatBar statBars[] = {
		{ "occ", lidarOccupation, COL_OCC },
		{ "act", lidarActivity,   COL_ACT },
	};
	float barY = HALF - 2 * (barH + barGap);
	for (auto & sb : statBars) {
		float fillW = ofClamp(sb.val, 0.f, 1.f) * S;
		ofSetColor(30); ofFill();
		ofDrawRectangle(-HALF, barY, S, barH);
		ofSetColor(sb.col, 180);
		ofDrawRectangle(-HALF, barY, fillW, barH);
		ofSetColor(sb.col, 220);
		ofDrawBitmapString(string(sb.label) + " " + ofToString(sb.val, 2), -HALF + 3, barY + barH - 1);
		barY += barH + barGap;
	}

	// clusters — dist is in mm, convert to metres for display
	for (auto & c : lidarClusters) {
		float distM = c.dist * 0.001f;
		float wx = distM * sinf(ofDegToRad(c.angle));
		float wy = distM * cosf(ofDegToRad(c.angle));
		float cpx = ofMap(wx, -RANGE, RANGE, -HALF, HALF);
		float cpy = ofMap(wy, -RANGE, RANGE,  HALF, -HALF);
		if (fabsf(cpx) > HALF || fabsf(cpy) > HALF) continue;

		ofSetColor(COL_CLUSTER);
		ofFill();
		ofDrawCircle(cpx, cpy, 6.f);
		ofSetColor(COL_CLUSTER_DIM);
		ofNoFill();
		ofDrawCircle(cpx, cpy, 6.f);
		ofSetColor(COL_CLUSTER);
		ofDrawBitmapString("id:" + ofToString(c.id)
		    + " d:" + ofToString(distM, 2) + "m"
		    + " a:" + ofToString(c.angle, 1)
		    + " pts:" + ofToString(c.pointCount),
		    cpx + 8, cpy + 4);
	}

	// frame + title
	ofSetColor(180);
	ofNoFill();
	ofDrawRectangle(-HALF, -HALF, S, S);
	ofDrawBitmapString("lidar top (dist/angle)  clusters:" + ofToString(lidarClusters.size()),
	    -HALF + 4, -HALF + 12);

	ofPopMatrix();
}
