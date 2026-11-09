// NieRWeather - XAudio2 output for the procedural weather synth.
#pragma once
#include "common.h"
#include "../third_party/weather_audio.h"

namespace nw {

bool AudioInit();           // starts XAudio2 (xaudio2_9.dll, built into Windows 10/11) + render thread
void AudioShutdown();
wxa::WeatherSynth* Synth(); // null if audio failed to start
void AudioScheduleThunder(float delaySec, float distance01);
void AudioTick(float dt);   // call once per frame (handles delayed thunder)
void AudioSetFootstepGain(float g);   // user volume * footstep volume

}  // namespace nw
