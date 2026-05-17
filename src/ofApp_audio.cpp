#include "ofApp.h"

//--------------------------------------------------------------
void ofApp::updateVolumeEnvelopes() {
    auto & vp = settings["presets"][currentPreset];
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
        case 4: sample = volBezierLUT[c][(int)(t * VOL_BEZIER_LUT_N) % VOL_BEZIER_LUT_N]; break;
        case 5: sample = 1.f - fabsf(t * 2.f - 1.f); break; // triangle
        }
        // remap envelope output from [0,1] to [envMin, envMax]
        const string minKeys[2] = { "volEnvMinL", "volEnvMinR" };
        const string maxKeys[2] = { "volEnvMaxL", "volEnvMaxR" };
        float envMin = effParams.count(minKeys[c]) ? effParams.at(minKeys[c]) : vp.value(minKeys[c], 0.f);
        float envMax = effParams.count(maxKeys[c]) ? effParams.at(maxKeys[c]) : vp.value(maxKeys[c], 1.f);
        volumeModulator[c] = ofMap(sample, 0.f, 1.f, envMin, envMax);
    }
}

//--------------------------------------------------------------
void ofApp::audioOut(ofSoundBuffer & buffer) {
	// snapshot all main-thread values once per buffer
	float vL     = effVolumeL*volumeFrequencyMultiplier;    // base volume after mod-matrix
	float vR     = effVolumeR*volumeFrequencyMultiplier;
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

//--------------------------------------------------------------
void ofApp::rebuildVolBezierLine(int c) {
	auto & p = volBezierPts[c];
	volBezierLines[c].clear();
	volBezierLines[c].addVertex(p[0].pos.x, p[0].pos.y);
	volBezierLines[c].bezierTo(p[1].pos.x, p[1].pos.y, p[1].pos.x, p[1].pos.y, p[2].pos.x, p[2].pos.y);
	volBezierLines[c].bezierTo(p[3].pos.x, p[3].pos.y, p[3].pos.x, p[3].pos.y, p[4].pos.x, p[4].pos.y);

	// Bake the bezier into a flat LUT so drawing code never calls getPointAtPercent per frame
	float halfH = VOL_BEZIER_H * 0.5f - 5.f;
	for (int k = 0; k < VOL_BEZIER_LUT_N; k++) {
		glm::vec3 pt = volBezierLines[c].getPointAtPercent((float)k / VOL_BEZIER_LUT_N);
		volBezierLUT[c][k] = ofClamp(ofMap(pt.y,
		    volBezierCenterY[c] + halfH, volBezierCenterY[c] - halfH,
		    0.f, 1.f), 0.f, 1.f);
	}
}
