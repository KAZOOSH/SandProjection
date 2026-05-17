#include "ofApp.h"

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
		ofJson arrW = ofJson::array(), arrV = ofJson::array();
		for (int i = 0; i < N_BEZIER_PTS; i++) {
			arrW.push_back(bezierPts[c][i].pos.y);
			arrV.push_back(volBezierPts[c][i].pos.y);
		}
		p[c == 0 ? "bezierL" : "bezierR"]       = arrW;
		p[c == 0 ? "volBezierL" : "volBezierR"] = arrV;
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
	for (int c = 0; c < 2; c++) {
		const string keyW = (c == 0 ? "bezierL"    : "bezierR");
		const string keyV = (c == 0 ? "volBezierL" : "volBezierR");
		if (p.contains(keyW) && p[keyW].is_array())
			for (int i = 0; i < N_BEZIER_PTS && i < (int)p[keyW].size(); i++)
				bezierPts[c][i].pos.y = p[keyW][i].get<float>();
		if (p.contains(keyV) && p[keyV].is_array())
			for (int i = 0; i < N_BEZIER_PTS && i < (int)p[keyV].size(); i++)
				volBezierPts[c][i].pos.y = p[keyV][i].get<float>();
		rebuildVolBezierLine(c);
	}
	rebuildBezierLines();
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
	for (int c = 0; c < 2; c++) {
		const string keyW = (c == 0 ? "bezierL"    : "bezierR");
		const string keyV = (c == 0 ? "volBezierL" : "volBezierR");
		if (p.contains(keyW) && p[keyW].is_array())
			for (int i = 0; i < N_BEZIER_PTS && i < (int)p[keyW].size(); i++)
				bezierPts[c][i].pos.y = p[keyW][i].get<float>();
		if (p.contains(keyV) && p[keyV].is_array())
			for (int i = 0; i < N_BEZIER_PTS && i < (int)p[keyV].size(); i++)
				volBezierPts[c][i].pos.y = p[keyV][i].get<float>();
		rebuildVolBezierLine(c);
	}
	rebuildBezierLines();

	// When both channels share the same base frequency, reset phases so they start in sync.
	if (fabsf(getF("freqMultiplierR", 1.f) - 1.f) < 0.001f) {
		phase  = 0.f;
		phaseR = 0.f;
	}

	presetEnterTime = ofGetElapsedTimef();
	stress = 0.f;
}
