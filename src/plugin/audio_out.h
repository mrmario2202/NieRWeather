// NieRWeather - XAudio2 output for the procedural weather synth.
#pragma once
#include "common.h"
#include "../third_party/weather_audio.h"

namespace nw {

bool AudioInit();           // true when output or background recovery is active
void AudioShutdown();       // asynchronous stop; worker owns resource teardown
// Development hook: request one engine recovery without changing synth state.
void AudioInjectOutputFault();
void AudioLogStatus();      // read-only atomic diagnostics; never touches worker-owned engine pointers
wxa::WeatherSynth* Synth(); // retained while output is unavailable; null if startup prerequisites failed
// thunder for a strike at world (x, z), heard after delaySec; it pans towards the strike as seen when it arrives
void AudioScheduleThunder(float delaySec, float distance01, float strikeX, float strikeZ);
// call once per frame (handles delayed thunder). camRight = the camera's right vector in world xz
void AudioTick(float dt, float camX, float camZ, float camRightX, float camRightZ);
void AudioSetFootstepGain(float g);   // user volume * footstep volume
void AudioPlayAlert(float gain);      // trigger ring; does not override the enabled flag (any thread)
void AudioSetAlertGain(float gain, bool enabled); // per-frame live ring gain/disable; disabling cancels, not pauses

// Mod-only dump of the final mix before the focus mute (what a focused player hears) to a WAV: float32, stereo, 48 kHz.
// Device output is muted while the game is not the foreground app; the dump is not.
// name is a bare file name written under <plugin dir>\audiodump\ (else %TEMP%\NieRWeather\audiodump\).
// Refused: bad name, non-positive maxSeconds (capped at 120), or a dump already active.
bool AudioDumpStart(const wchar_t* name, float maxSeconds);
void AudioDumpStop();     // blocks until the file is finalised
bool AudioDumpActive();   // true until the file is finalised (also after auto-stop)
uint32_t AudioDumpError(); // Win32 error that aborted the most recent dump (write failure); 0 = none

}  // namespace nw
