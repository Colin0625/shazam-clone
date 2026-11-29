
#include "miniaudio.h"

#include <iostream>
#include <vector>
#include <string>

int main() {
  
  ma_decoder decoder;


  std::string song_name = "NoSuchThing.mp3";

  if (ma_decoder_init_file(song_name.c_str(), nullptr, &decoder) != MA_SUCCESS) {
    std::cerr << "Failed to open or decode MP3 file.\n";
    return -1;
  } else {
    std::cout << "Successfully read " << song_name << std::endl;
  }

  ma_uint64 totalFrames = 0;
  ma_decoder_get_length_in_pcm_frames(&decoder, &totalFrames);
  ma_uint32 channels = decoder.outputChannels;

  std::cout << "Format: " << decoder.outputFormat
            << ", Channels: " << decoder.outputChannels
            << ", Sample Rate: " << decoder.outputSampleRate << " Hz\n";

  std::vector<float> audioSamples(totalFrames * channels);

  ma_uint64 framesRead = 0;
  ma_result result = ma_decoder_read_pcm_frames(&decoder, audioSamples.data(), totalFrames, &framesRead);

  if (result != MA_SUCCESS && result != MA_AT_END) {
    std::cerr << "Error reading PCM frames.\n";
    ma_decoder_uninit(&decoder);
    return -1;
  }

  audioSamples.resize(framesRead * channels);

  std::cout << "Decoded " << framesRead << " frames (" << audioSamples.size() << " total floats) at "
            << decoder.outputSampleRate << " Hz, " << channels << " channels.\n";



  // ma_engine engine;
  // if (ma_engine_init(nullptr, &engine) != MA_SUCCESS) {
  //   return -1;
  // }
  
  // ma_engine_play_sound(&engine, song_name.c_str(), nullptr);
  // std::cout << "Playing MP3. Press Enter to quit...";
  // std::cin.get();

  // ma_engine_uninit(&engine);


  













  ma_decoder_uninit(&decoder);
  
  return 0;
}