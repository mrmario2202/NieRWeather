// NieRWeather - XAudio2 output for the procedural weather synth.
#pragma once
#include "common.h"
#include "../third_party/weather_audio.h"

namespace nw {

bool AudioInit();           // starts XAudio2 (xaudio2_9.dll, built into Windows 10/11) + render thread
void AudioShutdown();       // asynchronous stop; worker owns resource teardown
// Development hook: request one engine recovery without changing synth state.
void AudioInjectOutputFault();
wxa::WeatherSynth* Synth(); // null if audio failed to start
// thunder for a strike at world (x, z), heard after delaySec; it pans towards the strike as seen when it arrives
void AudioScheduleThunder(float delaySec, float distance01, float strikeX, float strikeZ);
// call once per frame (handles delayed thunder). camRight = the camera's right vector in world xz
void AudioTick(float dt, float camX, float camZ, float camRightX, float camRightZ);
void AudioSetFootstepGain(float g);   // user volume * footstep volume

}  // namespace nw
