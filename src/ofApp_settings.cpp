#include "ofApp.h"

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

	presetEnterTime = ofGetElapsedTimef();
	stress = 0.f; // reset stress on preset change so it doesn't immediately re-trigger
}
