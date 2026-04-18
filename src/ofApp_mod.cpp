#include "ofApp.h"

//--------------------------------------------------------------
void ofApp::connectOscReceiver() {
	int port = settings.value("/oscReceiver/port"_json_pointer, 9000);
	oscReceiver.setup(port);
}

//--------------------------------------------------------------
void ofApp::updateModSystem() {
    auto & vp = settings["presets"][currentPreset];
    float now = ofGetElapsedTimef();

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

    // ── Decay leap accumulators ───────────────────────────────────────────────
    float occDecay = vp.value("leapOccupationDecay", 1.f);
    float actDecay = vp.value("leapActivityDecay",   1.f);
    leapOccupation = ofClamp(leapOccupation - occDecay * dt, 0.f, 1.f);
    leapActivity   = ofClamp(leapActivity   - actDecay * dt, 0.f, 1.f);
    oscInputValues["/leap/occupation#0"] = leapOccupation;
    oscInputValues["/leap/activity#0"]   = leapActivity;

    // ── Poll OSC receiver ─────────────────────────────────────────────────────
    while (oscReceiver.hasWaitingMessages()) {
        ofxOscMessage msg;
        oscReceiver.getNextMessage(msg);
        if (msg.getNumArgs() < 1) continue;
        string addr = msg.getAddress();

        // /leap/stats  arg0=occupation  arg1=activity
        if (addr == "/leap/stats" && msg.getNumArgs() >= 2) {
            leapOccupation = ofClamp(leapOccupation + msg.getArgAsFloat(0), 0.f, 1.f);
            leapActivity   = ofClamp(leapActivity   + msg.getArgAsFloat(1), 0.f, 1.f);
            oscInputValues["/leap/occupation#0"] = leapOccupation;
            oscInputValues["/leap/activity#0"]   = leapActivity;
            continue;
        }

        // /leap/blob/<i>/position  arg0=dist  arg1=height  arg2=angle
        // /leap/blob/<i>/velocity  arg0=vx    arg1=vy      arg2=vz    arg3=speed
        if (addr.substr(0, 11) == "/leap/blob/") {
            size_t slash = addr.find('/', 11);
            if (slash != string::npos) {
                int blobIdx = ofToInt(addr.substr(11, slash - 11));
                string type = addr.substr(slash + 1);
                if (blobIdx >= 0 && blobIdx < N_BLOBS) {
                    string pfx = "/leap/blob/" + ofToString(blobIdx) + "/";
                    if (type == "position" && msg.getNumArgs() >= 3) {
                        blobs[blobIdx].dist   = msg.getArgAsFloat(0);
                        blobs[blobIdx].height = msg.getArgAsFloat(1);
                        blobs[blobIdx].angle  = msg.getArgAsFloat(2);
                        oscInputValues[pfx + "dist#0"]   = blobs[blobIdx].dist;
                        oscInputValues[pfx + "height#0"] = blobs[blobIdx].height;
                        oscInputValues[pfx + "angle#0"]  = blobs[blobIdx].angle;
                    } else if (type == "velocity" && msg.getNumArgs() >= 4) {
                        blobs[blobIdx].vx    = msg.getArgAsFloat(0);
                        blobs[blobIdx].vy    = msg.getArgAsFloat(1);
                        blobs[blobIdx].vz    = msg.getArgAsFloat(2);
                        blobs[blobIdx].speed = msg.getArgAsFloat(3);
                        oscInputValues[pfx + "vx#0"]    = blobs[blobIdx].vx;
                        oscInputValues[pfx + "vy#0"]    = blobs[blobIdx].vy;
                        oscInputValues[pfx + "vz#0"]    = blobs[blobIdx].vz;
                        oscInputValues[pfx + "speed#0"] = blobs[blobIdx].speed;
                    }
                }
            }
            continue;
        }

        // Generic oscInputs remapping (configured in preset)
        for (auto & inp : vp.value("oscInputs", ofJson::array())) {
            if (inp.value("address", "") == addr) {
                int   argIdx = inp.value("argIndex", 0);
                if (argIdx >= msg.getNumArgs()) continue;
                float raw    = msg.getArgAsFloat(argIdx);
                float inMin  = inp.value("inMin",  0.f);
                float inMax  = inp.value("inMax",  1.f);
                float outMin = inp.value("outMin", 0.f);
                float outMax = inp.value("outMax", 1.f);
                string key = addr + "#" + ofToString(argIdx);
                oscInputValues[key] = ofMap(raw, inMin, inMax, outMin, outMax, true);
            }
        }
    }

    // Reload routes from preset JSON (cheap for typical route counts)
    modRoutes.clear();
    for (auto & r : vp.value("modRoutes", ofJson::array())) {
        ModRoute mr;
        mr.lfo         = r.value("lfo",         0);
        mr.oscAddress  = r.value("oscAddress",  string(""));
        mr.oscArgIndex = r.value("argIndex",    0);
        mr.target      = r.value("target",      string(""));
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
        string oscKey = route.oscAddress + "#" + ofToString(route.oscArgIndex);
        float lfoVal = route.oscAddress.empty()
            ? modLFOs[route.lfo].value
            : (oscInputValues.count(oscKey) ? oscInputValues.at(oscKey) : 0.f);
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
    effVolumeL   = eff.count("volumeL")         ? eff["volumeL"]         : (float)volumeL;
    effVolumeR   = eff.count("volumeR")         ? eff["volumeR"]         : (float)volumeR;
    effFreqMultR = eff.count("freqMultiplierR") ? eff["freqMultiplierR"] : freqMultiplierR;
    effPhaseOff  = eff.count("phaseOffset")     ? eff["phaseOffset"]     : (float)phaseOffset;

    // targetFrequency feeds phaseAdderTarget — override when a route modulates it
    float effFreq = eff.count("targetFrequency") ? eff["targetFrequency"] : (float)targetFrequency;
    phaseAdderTarget = (effFreq / (float)sampleRate) * glm::two_pi<float>();
}
