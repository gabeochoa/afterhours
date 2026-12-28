#include <cstdio>

#include "../../../../src/graphics_common.h"
#include "../../../../src/plugins/audio_helpers.h"

namespace audio = afterhours;

int main() {
  audio::InitAudioDevice();
  if (!audio::IsAudioDeviceReady()) {
    std::printf("no audio device; nothing to show\n");
    return 0;
  }
  audio::SetMasterVolume(0.f);

  audio::OwnedSound line = audio::synth::beep(220.f, 3.f);
  audio::PlaySound(line.handle);
  audio::SetSoundPitch(line.handle, 1.25f);
  audio::SetSoundPan(line.handle, 0.3f);
  std::printf("playing: %d\n", audio::IsSoundPlaying(line.handle));

  audio::PauseSound(line.handle);
  std::printf("paused:  %d\n", audio::IsSoundPlaying(line.handle));
  audio::ResumeSound(line.handle);
  std::printf("resumed: %d\n", audio::IsSoundPlaying(line.handle));

  audio::StopSound(line.handle);
  const bool stopped = !audio::IsSoundPlaying(line.handle);
  std::printf("skipped: %d\n", stopped);

  line.reset();
  audio::CloseAudioDevice();
  return stopped ? 0 : 1;
}
