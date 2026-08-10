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
    // Build param-range lookup once per frame instead of scanning per route.
    struct ParamRange { float min = -1e9f; float max = 1e9f; };
    map<string, ParamRange> paramRanges;
    if (settings.contains("ui")) {
        for (auto & e : settings["ui"]) {
            string n = e.value("name", "");
            if (!n.empty())
                paramRanges[n] = { e.value("min", -1e9f), e.value("max", 1e9f) };
        }
    }
    auto paramMin = [&](const string & n) { auto it = paramRanges.find(n); return it != paramRanges.end() ? it->second.min : -1e9f; };
    auto paramMax = [&](const string & n) { auto it = paramRanges.find(n); return it != paramRanges.end() ? it->second.max :  1e9f; };

    // ── Decay leap accumulators ───────────────────────────────────────────────
    float occDecay    = vp.value("leapOccupationDecay", 1.f);
    float stressDecay = vp.value("leapStressDecay",    1.f);
    //leapOccupation = ofClamp(leapOccupation - occDecay    * dt, 0.f, 1e9f);
    stress         = std::max(0.f, stress   - stressDecay * dt);


    oscInputValues["/leap/occupation#0"]  = leapOccupation;
    oscInputValues["/leap/activity#0"]    = activity;
    oscInputValues["/leap/stress#0"]      = stress;
    oscInputValues["/lidar/occupation#0"] = lidarOccupation;
    oscInputValues["/lidar/activity#0"]   = lidarActivity;


    // ── Cache oscInputs array once — avoids deep-copying the JSON array on every lookup ──
    static const ofJson emptyArr = ofJson::array();
    const ofJson & oscInputsCfg = vp.contains("oscInputs") ? vp["oscInputs"] : emptyArr;

    // Remap a raw value using an oscInputs config entry.
    // Normalises via inMin/inMax, applies a named curve, then scales to outMin/outMax.
    // Supported curves: linear (default), sin, sqrt, quad, cubic, smoothstep
    auto applyRemap = [](float raw, const ofJson & inp) -> float {
        float inMin  = inp.value("inMin",  0.f);
        float inMax  = inp.value("inMax",  1.f);
        float outMin = inp.value("outMin", 0.f);
        float outMax = inp.value("outMax", 1.f);
        string curve = inp.value("curve",  string("linear"));
        float t = ofClamp(ofMap(raw, inMin, inMax, 0.f, 1.f), 0.f, 1.f);
        if      (curve == "sin")        t = sinf(t * glm::half_pi<float>());
        else if (curve == "sqrt")       t = sqrtf(t);
        else if (curve == "quad")       t = t * t;
        else if (curve == "cubic")      t = t * t * t;
        else if (curve == "smoothstep") t = t * t * (3.f - 2.f * t);
        else if (curve == "pow")        t = powf(t, inp.value("exponent", 2.f));
        return ofMap(t, 0.f, 1.f, outMin, outMax);
    };

    // ── Process incoming OSC messages — capped per frame to prevent backlog stalls ──
    // Messages are processed inline (no intermediate vector) to avoid allocation overhead.
    // blobMap collects blob data; after the loop, blobs not seen this batch are dropped.
    static const int MAX_OSC_PER_FRAME = 64;
    map<int, Blob> blobMap;
    bool anyLeapMsg = false;
    vector<LidarCluster> lidarBatch;
    bool anyLidarMsg = false;

    for (int msgCount = 0; msgCount < MAX_OSC_PER_FRAME && oscReceiver.hasWaitingMessages(); ++msgCount) {
        ofxOscMessage msg;
        oscReceiver.getNextMessage(msg);
        if (msg.getNumArgs() < 1) continue;
        string addr = msg.getAddress();

        // /leap/stats  arg0=occupation  arg1=activity
        if (addr == "/leap/stats" && msg.getNumArgs() >= 2) {
            leapOccupation = msg.getArgAsFloat(0);
            activity   = msg.getArgAsFloat(1);
            stress += activity;
            oscInputValues["/leap/occupation#0"] = leapOccupation;
            oscInputValues["/leap/activity#0"]   = activity;
            anyLeapMsg = true;
            continue;
        }

        // /leap/blob/<i>/position  arg0=dist  arg1=height  arg2=angle
        // /leap/blob/<i>/velocity  arg0=vx    arg1=vy      arg2=vz    arg3=speed
        if (addr.size() > 11 && addr.substr(0, 11) == "/leap/blob/") {
            size_t slash = addr.find('/', 11);
            if (slash != string::npos) {
                int    blobIdx = ofToInt(addr.substr(11, slash - 11));
                string type    = addr.substr(slash + 1);
                Blob & b = blobMap[blobIdx];
                b.index  = blobIdx;
                if (type == "position" && msg.getNumArgs() >= 3) {
                    b.dist   = msg.getArgAsFloat(0);
                    b.height = msg.getArgAsFloat(1);
                    b.angle  = msg.getArgAsFloat(2);
                } else if (type == "velocity" && msg.getNumArgs() >= 4) {
                    b.vx    = msg.getArgAsFloat(0);
                    b.vy    = msg.getArgAsFloat(1);
                    b.vz    = msg.getArgAsFloat(2);
                    b.speed = msg.getArgAsFloat(3);
                }
                anyLeapMsg = true;
            }
            continue;
        }

        // Lidar scalar messages
        if (addr == "/lidar/occupation" && msg.getNumArgs() >= 1) {
            lidarOccupation = msg.getArgAsFloat(0);
            oscInputValues["/lidar/occupation#0"] = lidarOccupation;
            anyLidarMsg = true;
            continue;
        }
        if (addr == "/lidar/activity" && msg.getNumArgs() >= 1) {
            lidarActivity = msg.getArgAsFloat(0);
            oscInputValues["/lidar/activity#0"] = lidarActivity;
            anyLidarMsg = true;
            continue;
        }

        // Lidar cluster messages
        if (addr == "/lidar/clusters") {
            lidarBatch.clear(); // new bundle starts
            anyLidarMsg = true;
            continue;
        }
        if (addr == "/lidar/cluster" && msg.getNumArgs() >= 3) {
            LidarCluster c;
            c.id         = msg.getArgAsInt32(0);
            c.angle      = msg.getArgAsFloat(1);
            c.dist       = msg.getArgAsFloat(2);
            c.pointCount = msg.getNumArgs() >= 4 ? msg.getArgAsInt32(3) : 0;
            lidarBatch.push_back(c);
            anyLidarMsg = true;
            continue;
        }

        // Generic oscInputs — store raw value (per-route remap handles shaping)
        for (auto & inp : oscInputsCfg) {
            if (inp.value("address", "") == addr) {
                int argIdx = inp.value("argIndex", 0);
                if (argIdx >= msg.getNumArgs()) continue;
                string key = addr + "#" + ofToString(argIdx);
                float raw = msg.getArgAsFloat(argIdx);
                oscInputValues[key] = inp.contains("inMin") ? applyRemap(raw, inp) : raw;
            }
        }
    } // end message loop

    static const ofJson emptyObj = ofJson::object();
    auto findInpConfig = [&](const string & addr) -> const ofJson & {
        for (auto & inp : oscInputsCfg)
            if (inp.value("address", "") == addr) return inp;
        return emptyObj;
    };

    if (anyLeapMsg) {
        // Rebuild blobs vector — only blobs seen this batch survive
        blobs.clear();
        for (auto & kv : blobMap) {
            blobs.push_back(kv.second);
            const Blob & b = blobs.back();
            string pfx = "/leap/blob/" + ofToString(b.index) + "/";
            oscInputValues[pfx + "dist#0"]   = b.dist;
            oscInputValues[pfx + "height#0"] = b.height;
            oscInputValues[pfx + "angle#0"]  = b.angle;
            oscInputValues[pfx + "vx#0"]     = b.vx;
            oscInputValues[pfx + "vy#0"]     = b.vy;
            oscInputValues[pfx + "vz#0"]     = b.vz;
            oscInputValues[pfx + "speed#0"]  = b.speed;
        }

        // sort blobs ascending by dist (closest first)
        std::sort(blobs.begin(), blobs.end(),
                  [](const Blob & a, const Blob & b) { return a.dist < b.dist; });

        activeBlobs["closest"] = blobs.empty() ? ([]{ Blob b; b.index = -1; return b; }()) : blobs[0];
        activeBlobs["x"] = Blob();
        activeBlobs["x"].index = -1;

        activeBlobs["y"] = Blob();
        activeBlobs["y"].index = -1;

        map<string,size_t> nBlobsSide;
        nBlobsSide.insert(std::make_pair("x",0));
        nBlobsSide.insert(std::make_pair("y",0));

        for (auto& blob : blobs) {
            float a = blob.angle - blobGroupAngleBegin;
            if (a < -180){
                a += 360;
            }
            string side ="";
            if((a > 0 && a < 90) || (a > -180 && a < -90)){
                side = "x";
            }else{
                side = "y";
            }
            if(nBlobsSide[side] < maxBlobsPerSide){
                    activeBlobs[side].index = 0;
                    activeBlobs[side].dist = blob.dist;
                    activeBlobs[side].height = blob.height;
                    activeBlobs[side].speed = blob.speed;
                    nBlobsSide[side]++;
            }
            for (auto& b : nBlobsSide) {
                activeBlobs[b.first].dist /= b.second;
                activeBlobs[b.first].height /= b.second;
                activeBlobs[b.first].speed /= b.second;
            }
        } // end for blob

        // Publish activeBlobs as raw values — per-route remap handles shaping
        for (auto & kv : activeBlobs) {
            string pfx = "/leap/active/" + kv.first + "/";
            if (kv.second.index < 0) {
                for (auto & suffix : { "dist#0","height#0","angle#0","speed#0","vx#0","vy#0","vz#0" })
                    oscInputValues.erase(pfx + suffix);
                continue;
            }
            oscInputValues[pfx + "dist#0"]   = kv.second.dist;
            oscInputValues[pfx + "height#0"] = kv.second.height;
            oscInputValues[pfx + "angle#0"]  = kv.second.angle;
            oscInputValues[pfx + "speed#0"]  = kv.second.speed;
            oscInputValues[pfx + "vx#0"]     = kv.second.vx;
            oscInputValues[pfx + "vy#0"]     = kv.second.vy;
            oscInputValues[pfx + "vz#0"]     = kv.second.vz;
        }

    } // end if (anyLeapMsg)

    if (anyLidarMsg) {
        lidarClusters = lidarBatch;
        std::sort(lidarClusters.begin(), lidarClusters.end(),
            [](const LidarCluster & a, const LidarCluster & b) { return a.dist < b.dist; });

        oscInputValues["/lidar/clusters#0"] = (float)lidarClusters.size();

        if (!lidarClusters.empty()) {
            const auto & c = lidarClusters[0];
            oscInputValues["/lidar/closest/dist#0"]   = c.dist;
            oscInputValues["/lidar/closest/angle#0"]  = c.angle;
            oscInputValues["/lidar/closest/points#0"] = (float)c.pointCount;
        } else {
            for (const auto & k : { "/lidar/closest/dist#0", "/lidar/closest/angle#0", "/lidar/closest/points#0" })
                oscInputValues.erase(k);
        }
    }

    // Reload routes from preset JSON
    static const ofJson emptyRoutes = ofJson::array();
    const ofJson & routesCfg = vp.contains("modRoutes") ? vp["modRoutes"] : emptyRoutes;
    modRoutes.clear();
    for (auto & r : routesCfg) {
        ModRoute mr;
        mr.lfo         = r.value("lfo",         0);
        mr.oscAddress  = r.value("oscAddress",  string(""));
        mr.oscArgIndex = r.value("argIndex",    0);
        mr.target      = r.value("target",      string(""));
        mr.depth      = r.value("depth",       1.f);
        mr.multiply   = r.value("multiply",    false);
        mr.remapInMin   = r.value("remapInMin",   0.f);
        mr.remapInMax   = r.value("remapInMax",   1.f);
        mr.remapOutMin  = r.value("remapOutMin",  0.f);
        mr.remapOutMax  = r.value("remapOutMax",  1.f);
        mr.remapCurve   = r.value("remapCurve",   string("linear"));
        mr.remapExponent = r.value("remapExponent", 2.f);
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
        float neutralVal = route.multiply ? 1.0f : 0.5f;
        float fallback = neutralVal;
        for (auto & inp : oscInputsCfg) {
            if (inp.value("address", "") == route.oscAddress &&
                inp.value("argIndex", 0) == route.oscArgIndex &&
                inp.contains("default")) {
                fallback = inp.value("default", neutralVal);
                break;
            }
        }
        float lfoVal = route.oscAddress.empty()
            ? modLFOs[route.lfo].value
            : (oscInputValues.count(oscKey) ? oscInputValues.at(oscKey) : fallback);
        {
            float t = ofClamp(ofMap(lfoVal, route.remapInMin, route.remapInMax, 0.f, 1.f), 0.f, 1.f);
            if      (route.remapCurve == "sin")        t = sinf(t * glm::half_pi<float>());
            else if (route.remapCurve == "sqrt")       t = sqrtf(t);
            else if (route.remapCurve == "quad")       t = t * t;
            else if (route.remapCurve == "cubic")      t = t * t * t;
            else if (route.remapCurve == "smoothstep") t = t * t * (3.f - 2.f * t);
            else if (route.remapCurve == "pow")        t = powf(t, route.remapExponent);
            lfoVal = ofMap(t, 0.f, 1.f, route.remapOutMin, route.remapOutMax);
        }
        float base   = getEff(route.target);
        float result = route.multiply
            ? base * lfoVal
            : ofClamp(base + (lfoVal - 0.5f) * 2.f * route.depth,
                      paramMin(route.target), paramMax(route.target));
        eff[route.target] = result;
    }

    // Smooth preset transition: blend snapshot values toward new preset
    if (inTransition) {
        float elapsed = ofGetElapsedTimef() - transitionStartTime;
        float t = ofClamp(elapsed / transitionDurationSec, 0.f, 1.f);
        t = t * t * (3.f - 2.f * t); // smoothstep
        if (t >= 1.f) {
            inTransition = false;
            transitionFromParams.clear();
        } else {
            for (auto & kv : transitionFromParams) {
                float toVal = eff.count(kv.first) ? eff.at(kv.first) : getUiParamValue(kv.first);
                eff[kv.first] = ofLerp(kv.second, toVal, t);
            }
        }
    }

    // Apply LFO rate modulation — correct phase for any route that targeted modLfoNRate
    for (int i = 0; i < N_MOD_LFOS; i++) {
        string rateKey = "modLfo" + ofToString(i) + "Rate";
        if (!eff.count(rateKey)) continue;
        float effRate = eff.at(rateKey);
        modLFOs[i].phase = fmod(modLFOs[i].phase + (effRate - modLFOs[i].rate) * dt + 1.f, 1.f);
        modLFOs[i].rate  = effRate;
        float t = modLFOs[i].phase;
        switch (modLFOs[i].type) {
        case 0: modLFOs[i].value = modLFOs[i].staticValue; break;
        case 1: modLFOs[i].value = 0.5f + 0.5f * sinf(t * glm::two_pi<float>()); break;
        case 2: modLFOs[i].value = (t < 0.5f) ? 1.f : 0.f; break;
        case 3: modLFOs[i].value = t; break;
        case 4: modLFOs[i].value = 1.f - fabsf(t * 2.f - 1.f); break;
        }
    }

    // Apply bezier point modulation — convert normalized 0-1 back to pixel coords
    {
        bool rebuildWave = false, rebuildVol[2] = { false, false };
        float waveW = waveVisDimensions.x - waveVisDimensions.y;
        float maxH  = waveVisDimensions.y * 0.25f - 5.f;
        float halfH = VOL_BEZIER_H * 0.5f - 5.f;
        const string bzKeys[2]  = { "bezierL", "bezierR" };
        const string vbKeys[2]  = { "volBezierL", "volBezierR" };
        for (int c = 0; c < 2; c++) {
            for (int i = 0; i < N_BEZIER_PTS; i++) {
                string is = ofToString(i);
                string wky = bzKeys[c] + is;
                string wkx = bzKeys[c] + is + "x";
                if (eff.count(wky)) {
                    bezierPts[c][i].pos.y = ofMap(eff.at(wky), 0.f, 1.f,
                        bezierCenterY[c]+maxH, bezierCenterY[c]-maxH);
                    rebuildWave = true;
                } else {
                    bezierPts[c][i].pos.y = baseBezierY[c][i];
                }
                if (i > 0 && i < N_BEZIER_PTS - 1 && eff.count(wkx)) {
                    bezierPts[c][i].pos.x = ofMap(eff.at(wkx), 0.f, 1.f, 0.f, waveW);
                    rebuildWave = true;
                } else if (i > 0 && i < N_BEZIER_PTS - 1) {
                    bezierPts[c][i].pos.x = baseBezierX[c][i];
                }
                string vky = vbKeys[c] + is;
                string vkx = vbKeys[c] + is + "x";
                if (eff.count(vky)) {
                    volBezierPts[c][i].pos.y = ofMap(eff.at(vky), 0.f, 1.f,
                        volBezierCenterY[c]+halfH, volBezierCenterY[c]-halfH);
                    rebuildVol[c] = true;
                } else {
                    volBezierPts[c][i].pos.y = baseVolBezierY[c][i];
                }
                if (i > 0 && i < N_BEZIER_PTS - 1 && eff.count(vkx)) {
                    volBezierPts[c][i].pos.x = ofMap(eff.at(vkx), 0.f, 1.f, 0.f, waveW);
                    rebuildVol[c] = true;
                } else if (i > 0 && i < N_BEZIER_PTS - 1) {
                    volBezierPts[c][i].pos.x = baseVolBezierX[c][i];
                }
            }
            if (rebuildVol[c]) rebuildVolBezierLine(c);
        }
        if (rebuildWave) rebuildBezierLines();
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

//--------------------------------------------------------------
void ofApp::updatePresetTransitions() {
    float now = ofGetElapsedTimef();
    if (now < transitionCooldown) return;

    auto & vp = settings["presets"][currentPreset];
    auto transitions = vp.value("transitions", ofJson::array());
    if (transitions.empty()) return;

    string nextPreset;
    float  nextDuration = 0.f;

    for (auto & tr : transitions) {
        string cond = tr.value("condition", "");
        bool triggered = false;

        if (cond == "stress") {
            triggered = stress >= tr.value("threshold", 1e9f);
        } else if (cond == "time") {
            triggered = (now - presetEnterTime) >= tr.value("duration", 1e9f);
        }

        if (!triggered) continue;

        // resolve target: string → direct, array → random pick
        auto & tgt = tr["target"];
        if (tgt.is_string()) {
            nextPreset = tgt.get<string>();
        } else if (tgt.is_array() && !tgt.empty()) {
            int idx = (int)ofRandom(0, (float)tgt.size());
            idx = ofClamp(idx, 0, (int)tgt.size() - 1);
            nextPreset = tgt[idx].get<string>();
        }
        nextDuration = tr.value("transitionDuration", 0.f);
        break; // first triggered transition wins
    }

    if (!nextPreset.empty() && settings["presets"].contains(nextPreset)) {
        ofLogNotice("transition") << currentPreset << " -> " << nextPreset;
        startPresetTransition(nextPreset, nextDuration);
        transitionCooldown = now + 1.f;
    }
}
