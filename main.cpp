
#include "miniaudio.h"

#include <iostream>
#include <vector>
#include <string>
#include <cmath>
#include <numbers>

class BiquadLowPass {
private:
  float b0 = 0.0f, b1 = 0.0f, b2 = 0.0f;
  float a1 = 0.0f, a2 = 0.0f;
  float x1 = 0.0f, x2 = 0.0f; // Delayed inputs
  float y1 = 0.0f, y2 = 0.0f; // Delayed outputs

public:
  BiquadLowPass(float cutoffHz, float sampleRate) {
    // Q = 0.7071 (1 / sqrt(2)) gives a maximally flat Butterworth response
    constexpr float Q = 0.70710678f; 
    float omega = 2.0f * std::numbers::pi_v<float> * cutoffHz / sampleRate;
    float sinOmega = std::sin(omega);
    float cosOmega = std::cos(omega);
    float alpha = sinOmega / (2.0f * Q);

    float a0 = 1.0f + alpha;
    b0 = ((1.0f - cosOmega) / 2.0f) / a0;
    b1 = (1.0f - cosOmega) / a0;
    b2 = ((1.0f - cosOmega) / 2.0f) / a0;
    a1 = (-2.0f * cosOmega) / a0;
    a2 = (1.0f - alpha) / a0;
  }

  float processSample(float x0) {
    // Direct Form I difference equation
    float y0 = b0 * x0 + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;

    // Shift delay line
    x2 = x1;
    x1 = x0;
    y2 = y1;
    y1 = y0;

    return y0;
  }

  void processBuffer(std::vector<float>& buffer) {
    for (float& sample : buffer) {
      sample = processSample(sample);
    }
  }
};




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

  float freq = 100.0f;


  BiquadLowPass lp(freq, 44100.0f);
  lp.processBuffer(audioSamples);










  ma_encoder encoder;

  ma_encoder_config encoderConfig = ma_encoder_config_init(
    ma_encoding_format_wav,
    ma_format_f32,
    channels,
    decoder.outputSampleRate
  );

  if (ma_encoder_init_file("output.wav", &encoderConfig, &encoder) != MA_SUCCESS) {
    std::cerr << "Failed to initialize WAV encoder.\n";
    ma_decoder_uninit(&decoder);
    return -1;
  }

  ma_uint64 framesWritten = 0;

  ma_result writeResult = ma_encoder_write_pcm_frames(
      &encoder,
      audioSamples.data(),
      audioSamples.size() / channels,
      &framesWritten
  );

  ma_encoder_uninit(&encoder);

  if (writeResult != MA_SUCCESS || 
    framesWritten != audioSamples.size() / channels) {
    std::cerr << "Failed to write all audio frames.\n";
    ma_decoder_uninit(&decoder);
    return -1;
  }

  std::cout << "Successfully wrote " << framesWritten
            << " frames to output.wav\n";












  ma_decoder_uninit(&decoder);
  
  return 0;
}