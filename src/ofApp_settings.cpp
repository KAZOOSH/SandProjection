#include "ofApp.h"

//--------------------------------------------------------------
// Reads bezier point data from a preset JSON. Prefers the normalized scalar keys
// (bezierL0..4, bezierL1x..3x, etc.) when present — these are the canonical source,
// since both the mod system (getUiParamValue/setUiParamValue) and the web editor
// read/write them directly. Falls back to the legacy pixel-coordinate arrays
// (bezierL, bezierLx, ...) for presets that predate the normalized keys.
void ofApp::syncBezierFromPreset(ofJson & p) {
	float waveW = waveVisDimensions.x - waveVisDimensions.y;
	float maxH  = waveVisDimensions.y * 0.25f - 5.f;
	float halfH = VOL_BEZIER_H * 0.5f - 5.f;

	for (int c = 0; c < 2; c++) {
		string wPfx = (c == 0 ? "bezierL"    : "bezierR");
		string vPfx = (c == 0 ? "volBezierL" : "volBezierR");

		if (p.contains(wPfx + "0")) {
			for (int i = 0; i < N_BEZIER_PTS; i++) {
				float ny = p.value(wPfx + ofToString(i), 0.5f);
				float py = ofMap(ny, 0.f, 1.f, bezierCenterY[c]+maxH, bezierCenterY[c]-maxH);
				baseBezierY[c][i] = bezierPts[c][i].pos.y = py;

				float px = (i == 0) ? 0.f : (i == N_BEZIER_PTS - 1) ? waveW
					: ofMap(p.value(wPfx + ofToString(i) + "x", (float)i / (N_BEZIER_PTS - 1)), 0.f, 1.f, 0.f, waveW);
				baseBezierX[c][i] = bezierPts[c][i].pos.x = px;

				float nvy = p.value(vPfx + ofToString(i), 0.5f);
				float pvy = ofMap(nvy, 0.f, 1.f, volBezierCenterY[c]+halfH, volBezierCenterY[c]-halfH);
				baseVolBezierY[c][i] = volBezierPts[c][i].pos.y = pvy;

				float pvx = (i == 0) ? 0.f : (i == N_BEZIER_PTS - 1) ? waveW
					: ofMap(p.value(vPfx + ofToString(i) + "x", (float)i / (N_BEZIER_PTS - 1)), 0.f, 1.f, 0.f, waveW);
				baseVolBezierX[c][i] = volBezierPts[c][i].pos.x = pvx;
			}
		} else {
			// legacy pixel arrays
			const string keyWy = wPfx, keyWx = wPfx + "x", keyVy = vPfx, keyVx = vPfx + "x";
			if (p.contains(keyWy) && p[keyWy].is_array())
				for (int i = 0; i < N_BEZIER_PTS && i < (int)p[keyWy].size(); i++)
					baseBezierY[c][i] = bezierPts[c][i].pos.y = p[keyWy][i].get<float>();
			if (p.contains(keyWx) && p[keyWx].is_array())
				for (int i = 0; i < N_BEZIER_PTS && i < (int)p[keyWx].size(); i++)
					baseBezierX[c][i] = bezierPts[c][i].pos.x = p[keyWx][i].get<float>();
			if (p.contains(keyVy) && p[keyVy].is_array())
				for (int i = 0; i < N_BEZIER_PTS && i < (int)p[keyVy].size(); i++)
					baseVolBezierY[c][i] = volBezierPts[c][i].pos.y = p[keyVy][i].get<float>();
			if (p.contains(keyVx) && p[keyVx].is_array())
				for (int i = 0; i < N_BEZIER_PTS && i < (int)p[keyVx].size(); i++)
					baseVolBezierX[c][i] = volBezierPts[c][i].pos.x = p[keyVx][i].get<float>();
		}
		rebuildVolBezierLine(c);
	}
	rebuildBezierLines();
}

//--------------------------------------------------------------
float ofApp::getUiParamValue(const string & name) {
	if (name == "volumeL")         return volumeL;
	if (name == "volumeR")         return volumeR;
	if (name == "targetFrequency") return targetFrequency;
	if (name == "phaseOffset")     return phaseOffset;
	if (name == "waveformL")       return waveformL;
	if (name == "waveformR")       return waveformR;
	if (name == "volumeFrequencyMultiplierMin")     return volumeFrequencyMultiplierMin;
	if (name == "volumeFrequencyMultiplierShaper") return volumeFrequencyMultiplierShaper;
	// Bezier point positions — normalized 0-1 (Y: bottom→top, X: left→right)
	{
		float waveW = waveVisDimensions.x - waveVisDimensions.y;
		float maxH  = waveVisDimensions.y * 0.25f - 5.f;
		float halfH = VOL_BEZIER_H * 0.5f - 5.f;
		struct BzGet { const char* prefix; int prefixLen; int chan;
			float* baseY; float* baseX; float centerY; float rangeH; };
		BzGet bzChecks[] = {
			{ "bezierL",    7,  0, baseBezierY[0],    baseBezierX[0],    bezierCenterY[0],    maxH  },
			{ "bezierR",    7,  1, baseBezierY[1],    baseBezierX[1],    bezierCenterY[1],    maxH  },
			{ "volBezierL", 10, 0, baseVolBezierY[0], baseVolBezierX[0], volBezierCenterY[0], halfH },
			{ "volBezierR", 10, 1, baseVolBezierY[1], baseVolBezierX[1], volBezierCenterY[1], halfH },
		};
		for (auto & bz : bzChecks) {
			if ((int)name.size() >= bz.prefixLen + 1 && name.compare(0, bz.prefixLen, bz.prefix) == 0) {
				int idx = name[bz.prefixLen] - '0';
				if (idx < 0 || idx >= N_BEZIER_PTS) continue;
				bool isX = ((int)name.size() >= bz.prefixLen + 2 && name[bz.prefixLen + 1] == 'x');
				if (isX) return ofMap(bz.baseX[idx], 0.f, waveW, 0.f, 1.f);
				else     return ofMap(bz.baseY[idx], bz.centerY + bz.rangeH, bz.centerY - bz.rangeH, 0.f, 1.f);
			}
		}
	}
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

	// Bezier point setters — normalized 0-1 → pixel
	{
		float waveW = waveVisDimensions.x - waveVisDimensions.y;
		float maxH  = waveVisDimensions.y * 0.25f - 5.f;
		float halfH = VOL_BEZIER_H * 0.5f - 5.f;
		struct BzSet { const char* prefix; int prefixLen; int chan; bool isVol;
			float* baseY; float* baseX; float centerY; float rangeH; };
		BzSet bzChecks[] = {
			{ "bezierL",    7,  0, false, baseBezierY[0],    baseBezierX[0],    bezierCenterY[0],    maxH  },
			{ "bezierR",    7,  1, false, baseBezierY[1],    baseBezierX[1],    bezierCenterY[1],    maxH  },
			{ "volBezierL", 10, 0, true,  baseVolBezierY[0], baseVolBezierX[0], volBezierCenterY[0], halfH },
			{ "volBezierR", 10, 1, true,  baseVolBezierY[1], baseVolBezierX[1], volBezierCenterY[1], halfH },
		};
		for (auto & bz : bzChecks) {
			if ((int)name.size() < bz.prefixLen + 1 || name.compare(0, bz.prefixLen, bz.prefix) != 0) continue;
			int idx = name[bz.prefixLen] - '0';
			if (idx < 0 || idx >= N_BEZIER_PTS) continue;
			bool isX = ((int)name.size() >= bz.prefixLen + 2 && name[bz.prefixLen + 1] == 'x');
			if (isX) {
				float px = ofMap(clamped, 0.f, 1.f, 0.f, waveW);
				bz.baseX[idx] = px;
				if (bz.isVol) volBezierPts[bz.chan][idx].pos.x = px;
				else          bezierPts[bz.chan][idx].pos.x = px;
			} else {
				float py = ofMap(clamped, 0.f, 1.f, bz.centerY + bz.rangeH, bz.centerY - bz.rangeH);
				bz.baseY[idx] = py;
				if (bz.isVol) volBezierPts[bz.chan][idx].pos.y = py;
				else          bezierPts[bz.chan][idx].pos.y = py;
			}
			if (bz.isVol) rebuildVolBezierLine(bz.chan);
			else          rebuildBezierLines();
			return;
		}
	}

	if (name == "volumeFrequencyMultiplierMin") {
		volumeFrequencyMultiplierMin = clamped;
		settings["volumeFrequencyMultiplierMin"] = clamped;
		float f = targetFrequency;
		frequencyChanged(f);
		return;
	}
	if (name == "volumeFrequencyMultiplierShaper") {
		volumeFrequencyMultiplierShaper = clamped;
		settings["volumeFrequencyMultiplierShaper"] = clamped;
		float f = targetFrequency;
		frequencyChanged(f);
		return;
	}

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
	for (int c = 0; c < 2; c++) {
		ofJson arrWy = ofJson::array(), arrWx = ofJson::array();
		ofJson arrVy = ofJson::array(), arrVx = ofJson::array();
		for (int i = 0; i < N_BEZIER_PTS; i++) {
			arrWy.push_back(baseBezierY[c][i]);
			arrWx.push_back(baseBezierX[c][i]);
			arrVy.push_back(baseVolBezierY[c][i]);
			arrVx.push_back(baseVolBezierX[c][i]);
		}
		p[c == 0 ? "bezierL"     : "bezierR"]     = arrWy;
		p[c == 0 ? "bezierLx"    : "bezierRx"]    = arrWx;
		p[c == 0 ? "volBezierL"  : "volBezierR"]  = arrVy;
		p[c == 0 ? "volBezierLx" : "volBezierRx"] = arrVx;

		// also sync the normalized scalar keys (bezierL0..4, bezierL1x..3x, etc.)
		// so the web editor — which reads them directly from JSON — stays in sync
		string wPfx = (c == 0 ? "bezierL" : "bezierR");
		string vPfx = (c == 0 ? "volBezierL" : "volBezierR");
		for (int i = 0; i < N_BEZIER_PTS; i++) {
			string wy = wPfx + ofToString(i);
			string vy = vPfx + ofToString(i);
			p[wy] = getUiParamValue(wy);
			p[vy] = getUiParamValue(vy);
			if (i > 0 && i < N_BEZIER_PTS - 1) {
				string wx = wPfx + ofToString(i) + "x";
				string vx = vPfx + ofToString(i) + "x";
				p[wx] = getUiParamValue(wx);
				p[vx] = getUiParamValue(vx);
			}
		}
	}
	// all other params already live in settings["presets"][currentPreset]
	settings["volumeFrequencyMultiplierMin"]     = volumeFrequencyMultiplierMin;
	settings["volumeFrequencyMultiplierShaper"] = volumeFrequencyMultiplierShaper;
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
	volumeFrequencyMultiplierMin     = settings.value("volumeFrequencyMultiplierMin",     0.1f);
	volumeFrequencyMultiplierShaper = settings.value("volumeFrequencyMultiplierShaper", 2.0f);
	syncBezierFromPreset(p);
}

//--------------------------------------------------------------
void ofApp::startPresetTransition(const string & toPreset, float duration) {
	transitionFromParams.clear();
	for (auto & kv : effParams)
		transitionFromParams[kv.first] = kv.second;
	auto snapIfMissing = [&](const string & k, float v) {
		if (!transitionFromParams.count(k)) transitionFromParams[k] = v;
	};
	snapIfMissing("volumeL",         (float)volumeL);
	snapIfMissing("volumeR",         (float)volumeR);
	snapIfMissing("targetFrequency", (float)targetFrequency);
	snapIfMissing("phaseOffset",     (float)phaseOffset);
	snapIfMissing("freqMultiplierR", freqMultiplierR);
	if (settings.contains("ui")) {
		for (auto & elem : settings["ui"]) {
			string n = elem.value("name", "");
			if (!n.empty() && n != "volumeFrequencyMultiplierMin" && n != "volumeFrequencyMultiplierShaper" && !transitionFromParams.count(n))
				transitionFromParams[n] = getUiParamValue(n);
		}
	}
	transitionStartTime   = ofGetElapsedTimef();
	transitionDurationSec = duration;
	inTransition          = (duration > 0.f);
	loadPreset(toPreset);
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
	syncBezierFromPreset(p);

	// When both channels share the same base frequency, reset phases so they start in sync.
	if (fabsf(getF("freqMultiplierR", 1.f) - 1.f) < 0.001f) {
		phase  = 0.f;
		phaseR = 0.f;
	}

	presetEnterTime = ofGetElapsedTimef();
	stress = 0.f;
}
