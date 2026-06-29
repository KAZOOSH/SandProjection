#include "ofApp.h"

//--------------------------------------------------------------
void ofApp::connectOsc() {
	string ip   = settings.value("/strobe/ip"_json_pointer,   string("127.0.0.1"));
	int    port = settings.value("/strobe/port"_json_pointer, 1234);
	if (ip.empty()) ip = "127.0.0.1";
	oscSender.setup(ip, port);
	oscConnected = true;
}

//--------------------------------------------------------------
// Called every update(). Sends at most every OSC_SEND_INTERVAL seconds.
// Wire format kept identical to the Wemos firmware so no reflash is needed:
// color is always white (255,255,255) and sync mode is always 0 (free-run).
void ofApp::sendStrobeState() {
	if (!oscConnected) return;

	auto & p = settings["presets"][currentPreset];
	auto effOr = [&](const string & key, float def) -> float {
		return effParams.count(key) ? effParams.at(key) : p.value(key, def);
	};
	float freqRatio   = effOr("strobeRatio",      1.0f);
	float strobeFreq  = effOr("targetFrequency", (float)targetFrequency) * freqRatio;
	float dutyRatio   = ofClamp(effOr("strobeDutyRatio", 0.5f), 0.01f, 0.99f);
	int   periodUs    = (strobeFreq > 0.01f) ? (int)(1000000.0f / strobeFreq) : 100000;
	int   onUs        = (int)(periodUs * dutyRatio);
	int   offUs       = periodUs - onUs;
	int   brightness  = (int)effOr("strobeBrightness", 200);

	float now = ofGetElapsedTimef();
	if (now - lastOscSendTime < OSC_SEND_INTERVAL) return;
	lastOscSendTime = now;

	float audioPhaseNorm = fmod((float)phase / glm::two_pi<float>(), 1.0f);
	int   syncPosUs      = (int)(fmod(audioPhaseNorm * freqRatio, 1.0f) * periodUs);
	int   phaseOffsetUs  = p.value("strobePhaseUs", 0);
	syncPosUs = (int)(((long)syncPosUs + phaseOffsetUs) % periodUs);
	if (syncPosUs < 0) syncPosUs += periodUs;

	// Skip if the previous async send hasn't finished — avoids queuing blocked
	// sends when the Wemos is unreachable.
	if (strobeSendFuture.valid() &&
	    strobeSendFuture.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
	    return;

	ofxOscMessage m;
	m.setAddress("/strobe/state");
	m.addIntArg(onUs);
	m.addIntArg(offUs);
	m.addIntArg(syncPosUs);
	m.addIntArg(255);          // r — fixed white
	m.addIntArg(255);          // g
	m.addIntArg(255);          // b
	m.addIntArg(brightness);
	m.addIntArg(0);            // sync — always free-run

	strobeSendFuture = std::async(std::launch::async, [this, m = std::move(m)]() mutable {
	    oscSender.sendMessage(m, false);
	});
}
