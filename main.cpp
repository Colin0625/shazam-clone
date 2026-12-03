
#include "miniaudio.h"

#include <iostream>
#include <vector>
#include <string>
#include <cmath>
#include <numbers>
#include <complex>
#include <fstream>
#include <cstdlib>
#include <algorithm>
#include <iomanip>
#include <cstdint>
#include <stdexcept>


constexpr int SAMPLE_RATE = 11025;
constexpr int WINDOW_SIZE = 1024;
constexpr int HOP_SIZE = 64;

constexpr int TIME_RADIUS = 64;
constexpr int FREQ_RADIUS = 20;
constexpr float MIN_DB = -40.0f;

constexpr int FAN_OUT = 10;
constexpr int MIN_TIME_DELTA = 10;
constexpr int MAX_TIME_DELTA = 300;
constexpr int MAX_FREQ_DELTA = 150;





struct Fingerprint {
  uint32_t hash;
  uint32_t songID;
  uint32_t anchorTime;
};

const double PI = std::acos(-1.0);

std::vector<float> fft(const std::vector<float>& samples) {
  if (samples.size() < 2) {
    throw std::invalid_argument("Invalid FFT window size");
  }

  // Find the next power of two
  size_t n = 1;
  while (n < samples.size()) {
    n *= 2;
  }

  std::vector<std::complex<double>> data(n);

  // Apply Hann window and copy samples
  double windowSum = 0.0;

  for (size_t i = 0; i < samples.size(); i++) {
    double window = 0.5 * (
      1.0 - std::cos(
        2.0 * std::numbers::pi_v<double> *
        i / samples.size()
      )
    );

    data[i] = samples[i] * window;
    windowSum += window;
  }

  // Bit-reversal permutation
  for (size_t i = 1, j = 0; i < n; i++) {
    size_t bit = n >> 1;

    for (; j & bit; bit >>= 1) {
      j ^= bit;
    }

    j ^= bit;

    if (i < j) {
      std::swap(data[i], data[j]);
    }
  }

  // Cooley-Tukey FFT
  for (size_t len = 2; len <= n; len <<= 1) {
    double angle =
      -2.0 * std::numbers::pi_v<double> / len;

    std::complex<double> wlen(
      std::cos(angle),
      std::sin(angle)
    );

    for (size_t i = 0; i < n; i += len) {
      std::complex<double> w(1.0, 0.0);

      for (size_t j = 0; j < len / 2; j++) {
        auto u = data[i + j];
        auto v = data[i + j + len / 2] * w;

        data[i + j] = u + v;
        data[i + j + len / 2] = u - v;

        w *= wlen;
      }
    }
  }

  // Calculate one-sided frequency magnitudes
  std::vector<float> magnitudes(n / 2 + 1);

  for (size_t i = 0; i <= n / 2; i++) {
    double scale =
      (i == 0 || i == n / 2) ? 1.0 : 2.0;

    magnitudes[i] =
      scale * std::abs(data[i]) / windowSum;
  }

  return magnitudes;
}





std::vector<std::vector<float>> create_spectrogram(
  const std::vector<float>& downsampled
) {
  constexpr int MAX_FREQUENCY = SAMPLE_RATE / 2;

  std::vector<std::vector<float>> spectrogram;

  size_t totalFrames = downsampled.size() / 2;

  std::vector<float> window(WINDOW_SIZE);

  for (size_t i = 0; i + WINDOW_SIZE <= totalFrames; i += HOP_SIZE) {

    // Extract window and convert stereo to mono
    for (size_t j = 0; j < WINDOW_SIZE; j++) {
      float left = downsampled[(i + j) * 2];
      float right = downsampled[(i + j) * 2 + 1];

      window[j] = (left + right) / 2.0f;
    }

    // Calculate frequency magnitudes for this window
    spectrogram.push_back(
      fft(window)
    );
  }

  return spectrogram;
}






void display_spectrogram(
  const std::vector<std::vector<float>>& spectrogram
) {
  if (spectrogram.empty() || spectrogram[0].empty()) {
      return;
  }

  size_t timeBins = spectrogram.size();
  size_t freqBins = spectrogram[0].size();

  std::ofstream file("spectrogram.html");

  if (!file) {
      std::cerr << "Failed to create spectrogram file.\n";
      return;
  }

  file << R"HTML(
          <!DOCTYPE html>
          <html>
          <head>
              <title>Audio Spectrogram</title>
              <script src="plotly.min.js"></script>
          </head>
          <body style="margin:0;">
              <div id="spectrogram" style="width:100vw;height:100vh;"></div>
              <script>
              const z = [
          )HTML";

  // Find maximum magnitude for normalization
  float maxMagnitude = 1e-10f;

  for (const auto& frame : spectrogram) {
      for (float magnitude : frame) {
          maxMagnitude = std::max(maxMagnitude, magnitude);
      }
  }

  file << std::fixed << std::setprecision(2);

  // Plotly expects z[frequency][time]
  for (size_t f = 0; f < freqBins; f++) {
      file << "[";

      for (size_t t = 0; t < timeBins; t++) {
          float magnitude = spectrogram[t][f];

          float db = 20.0f * std::log10(
              std::max(magnitude / maxMagnitude, 1e-10f)
          );

          file << std::max(db, -80.0f);

          if (t + 1 < timeBins) {
              file << ",";
          }
      }

      file << "]";

      if (f + 1 < freqBins) {
          file << ",\n";
      }
  }

  file << "];\n";

  file << std::setprecision(10);

  // Time axis spacing
  file << "const dt = "
        << static_cast<double>(HOP_SIZE) / SAMPLE_RATE
        << ";\n";

  // Frequency axis spacing
  file << "const df = "
        << static_cast<double>(SAMPLE_RATE) / WINDOW_SIZE
        << ";\n";

  file << R"HTML(
          Plotly.newPlot("spectrogram", [{
              z: z,
              x0: 0,
              dx: dt,
              y0: 0,
              dy: df,
              type: "heatmap",
              colorscale: [
                  [0.0, "#000004"],
                  [0.1, "#160b39"],
                  [0.2, "#420a68"],
                  [0.3, "#6a176e"],
                  [0.4, "#932667"],
                  [0.5, "#bc3754"],
                  [0.6, "#dd513a"],
                  [0.7, "#f37819"],
                  [0.8, "#fca50a"],
                  [0.9, "#f6d746"],
                  [1.0, "#fcffa4"]
              ],
              autocolorscale: false,
              zmin: -80,
              zmax: 0,
              colorbar: {
                  title: {text: "dB"}
              },
              hovertemplate:
                  "Time: %{x:.3f} s<br>" +
                  "Frequency: %{y:.1f} Hz<br>" +
                  "Magnitude: %{z:.1f} dB" +
                  "<extra></extra>"
          }], {
              title: {text: "Audio Spectrogram"},
              xaxis: {
                  title: {text: "Time (seconds)"}
              },
              yaxis: {
                  title: {text: "Frequency (Hz)"}
              },
              paper_bgcolor: "#111111",
              plot_bgcolor: "#111111",
              font: {
                  color: "#ffffff"
              }
          }, {
              responsive: true,
              scrollZoom: true
          });
          </script>
      </body>
      </html>
      )HTML";

  file.close();

  // Open the spectrogram in the default Linux browser
  std::system("explorer.exe spectrogram.html");
}






struct Peak {
  size_t time;
  size_t frequency;
  float magnitude;
};  




std::vector<Peak> create_constellation_map(
    const std::vector<std::vector<float>>& spectrogram
) {
  std::vector<Peak> peaks;

  if (spectrogram.empty() || spectrogram[0].empty()) {
    return peaks;
  }

  int timeBins = spectrogram.size();
  int freqBins = spectrogram[0].size();

  // Find the strongest magnitude in the spectrogram
  float maxMagnitude = 0.0f;

  for (const auto& frame : spectrogram) {
    for (float magnitude : frame) {
      maxMagnitude = std::max(maxMagnitude, magnitude);
    }
  }

  if (maxMagnitude <= 0.0f) {
    return peaks;
  }

  // Convert the decibel threshold to linear amplitude
  float threshold =
      maxMagnitude * std::pow(10.0f, MIN_DB / 20.0f);

  // Iterate through the spectrogram
  for (int t = TIME_RADIUS;
       t < timeBins - TIME_RADIUS; t++) {

    for (int f = FREQ_RADIUS + 1;
         f < freqBins - FREQ_RADIUS; f++) {

      float magnitude = spectrogram[t][f];

      if (magnitude < threshold) {
        continue;
      }

      bool isPeak = true;

      // Search the surrounding time-frequency neighborhood
      for (int dt = -TIME_RADIUS;
           dt <= TIME_RADIUS && isPeak; dt++) {

        for (int df = -FREQ_RADIUS;
             df <= FREQ_RADIUS; df++) {

          if (dt == 0 && df == 0) {
            continue;
          }

          if (spectrogram[t + dt][f + df] >= magnitude) {
            isPeak = false;
            break;
          }
        }
      }

      if (isPeak) {
        peaks.push_back({
          static_cast<size_t>(t),
          static_cast<size_t>(f),
          magnitude
        });
      }
    }
  }

  std::cout << "Detected " << peaks.size()
            << " constellation peaks.\n";

  return peaks;
}



void display_constellation_map(
    const std::vector<Peak>& peaks
) {
  std::ofstream file("constellation.html");

  if (!file) {
    std::cerr << "Failed to create constellation file.\n";
    return;
  }

  file << R"HTML(
<!DOCTYPE html>
<html>
<head>
  <title>Constellation Map</title>
  <script src="plotly.min.js"></script>
</head>
<body style="margin:0;">
  <div id="constellation"
       style="width:100vw;height:100vh;"></div>
  <script>
)HTML";

  file << std::fixed << std::setprecision(6);

  // Generate the time coordinates
  file << "const times = [";

  for (size_t i = 0; i < peaks.size(); i++) {
    double time = static_cast<double>(peaks[i].time)
                  * HOP_SIZE / SAMPLE_RATE;

    file << time;

    if (i + 1 < peaks.size()) {
      file << ",";
    }
  }

  file << "];\n";

  // Generate the frequency coordinates
  file << "const frequencies = [";

  for (size_t i = 0; i < peaks.size(); i++) {
    double frequency =
        static_cast<double>(peaks[i].frequency)
        * SAMPLE_RATE / WINDOW_SIZE;

    file << frequency;

    if (i + 1 < peaks.size()) {
      file << ",";
    }
  }

  file << "];\n";

  // Generate the magnitude values
  file << "const magnitudes = [";

  for (size_t i = 0; i < peaks.size(); i++) {
    file << peaks[i].magnitude;

    if (i + 1 < peaks.size()) {
      file << ",";
    }
  }

  file << "];\n";

  file << R"HTML(
    Plotly.newPlot("constellation", [{
        x: times,
        y: frequencies,
        text: magnitudes,
        type: "scattergl",
        mode: "markers",
        marker: {
            size: 3,
            color: "#ffffff",
            opacity: 0.85
        },
        hovertemplate:
            "Time: %{x:.3f} s<br>" +
            "Frequency: %{y:.1f} Hz<br>" +
            "Magnitude: %{text}<extra></extra>"
    }], {
        title: {text: "Audio Constellation Map"},
        xaxis: {
            title: {text: "Time (seconds)"},
            gridcolor: "#252525"
        },
        yaxis: {
            title: {text: "Frequency (Hz)"},
            gridcolor: "#252525",
            rangemode: "tozero"
        },
        paper_bgcolor: "#111111",
        plot_bgcolor: "#111111",
        font: {
            color: "#ffffff"
        }
    }, {
        responsive: true,
        scrollZoom: true
    });
    </script>
</body>
</html>
)HTML";

  file.close();

  std::cout << "Generated constellation.html\n";

  std::system("explorer.exe constellation.html");
}












std::vector<Fingerprint> create_fingerprints(
    const std::vector<Peak>& peaks,
    uint32_t songID
) {
  constexpr int FAN_OUT = 10;
  constexpr int MIN_TIME_DELTA = 10;
  constexpr int MAX_TIME_DELTA = 300;
  constexpr int MAX_FREQ_DELTA = 150;

  std::vector<Fingerprint> fingerprints;
  fingerprints.reserve(peaks.size() * FAN_OUT);

  // Iterate over every peak as an anchor
  for (size_t i = 0; i < peaks.size(); i++) {
    const Peak& anchor = peaks[i];

    int targetsFound = 0;

    // Search forward through the target zone
    for (size_t j = i + 1; j < peaks.size(); j++) {
      const Peak& target = peaks[j];

      size_t deltaTime = target.time - anchor.time;

      // Beyond the target zone
      if (deltaTime > MAX_TIME_DELTA) {
        break;
      }

      // Too close to the anchor
      if (deltaTime < MIN_TIME_DELTA) {
        continue;
      }

      int deltaFreq = std::abs(
          static_cast<int>(target.frequency) -
          static_cast<int>(anchor.frequency)
      );

      // Outside the frequency boundaries
      if (deltaFreq > MAX_FREQ_DELTA) {
        continue;
      }

      uint32_t f1 = static_cast<uint32_t>(anchor.frequency);
      uint32_t f2 = static_cast<uint32_t>(target.frequency);
      uint32_t dt = static_cast<uint32_t>(deltaTime);

      // Pack the three values into a 32-bit integer
      uint32_t hash = (f1 << 22) | (f2 << 12) | dt;

      fingerprints.push_back({
        hash,
        songID,
        static_cast<uint32_t>(anchor.time)
      });

      targetsFound++;

      // Limit the number of targets per anchor
      if (targetsFound >= FAN_OUT) {
        break;
      }
    }
  }

  std::cout << "Generated " << fingerprints.size()
            << " fingerprints for song " << songID
            << '\n';

  return fingerprints;
}







void save_fingerprints(
    const std::vector<Fingerprint>& fingerprints,
    const std::string& filename
) {
  std::ofstream file(
      filename,
      std::ios::binary | std::ios::app
  );

  if (!file) {
    throw std::runtime_error(
        "Failed to open fingerprint database"
    );
  }

  for (const Fingerprint& fp : fingerprints) {
    file.write(
        reinterpret_cast<const char*>(&fp.hash),
        sizeof(fp.hash)
    );

    file.write(
        reinterpret_cast<const char*>(&fp.songID),
        sizeof(fp.songID)
    );

    file.write(
        reinterpret_cast<const char*>(&fp.anchorTime),
        sizeof(fp.anchorTime)
    );
  }

  file.close();

  if (!file) {
    throw std::runtime_error(
        "Failed to write fingerprint database"
    );
  }

  std::cout << "Saved " << fingerprints.size()
            << " fingerprints to " << filename
            << '\n';

  std::cout << "Bytes added: "
            << fingerprints.size() * 12
            << '\n';
}







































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



int write_output_audio_file(ma_uint32 channels, ma_decoder& decoder, std::vector<float>& audioSamples, std::string fileName, ma_uint32 sample_rate) {
  ma_encoder encoder;

  ma_encoder_config encoderConfig = ma_encoder_config_init(
    ma_encoding_format_wav,
    ma_format_f32,
    channels,
    sample_rate
  );

  if (ma_encoder_init_file(fileName.c_str(), &encoderConfig, &encoder) != MA_SUCCESS) {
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
            << " frames to " << fileName << " at " << sample_rate << " Hz\n";
  return 0;
}

std::vector<float> downsample_2_channels(int factor, std::vector<float>& audioSamples) {
  int output_sample_count = audioSamples.size()/2/factor;

  std::vector<float> res(output_sample_count*2);

  for (int i{}; i < output_sample_count; i++) {
    res[i*2] = audioSamples[i*factor*2];
    res[i*2 +1] = audioSamples[(i*factor*2)+1];
  }

  return res;
}


int main(int argc, char* argv[]) {
  
  if (argc < 4) {
    std::cerr << "wrong usage\n";
    return -1;
  }
  std::string song_name = argv[1];

  bool save = false;
  int id = -1;
  std::string save_str = argv[2];
  if (save_str == "-s") {
    save = true;
    id = std::stoi(argv[3]);
  }

  ma_decoder decoder;

  ma_decoder_config config =
    ma_decoder_config_init(ma_format_f32, 2, 44100);

  if (ma_decoder_init_file(
      song_name.c_str(), &config, &decoder
  ) != MA_SUCCESS) {
    throw std::runtime_error("Failed to decode audio");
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

  float freq = 5000.0f;
  int biquad_chain_count = 4;

  for (int i = 0; i < biquad_chain_count; i++) {
    BiquadLowPass left(freq, decoder.outputSampleRate);
    BiquadLowPass right(freq, decoder.outputSampleRate);

    for (size_t j = 0; j < audioSamples.size(); j += 2) {
      audioSamples[j] = left.processSample(audioSamples[j]);
      audioSamples[j + 1] = right.processSample(audioSamples[j + 1]);
    }
  }


  //write_output_audio_file(channels, decoder, audioSamples, "output.wav", decoder.outputSampleRate);

  int factor = 4;
  std::vector<float> downsampled = downsample_2_channels(factor, audioSamples);

  //write_output_audio_file(channels, decoder, downsampled, "output_downsampled.wav", decoder.outputSampleRate/factor);

  


  std::cout << "Creating spectrogram" << std::endl;
  std::vector<std::vector<float>> spectrogram = create_spectrogram(downsampled);

  std::cout << "Creating constellation map" << std::endl;
  std::vector<Peak> constellation =
    create_constellation_map(spectrogram);

  // display_spectrogram(spectrogram);
  // display_constellation_map(constellation);


  if (save) {
    std::cout << "Creating fingerprints" << std::endl;
    uint32_t songID = static_cast<uint32_t>(id);

    std::vector<Fingerprint> fingerprints =
        create_fingerprints(constellation, songID);

    std::cout << "Saving fingerprints" << std::endl;  
    save_fingerprints(fingerprints, "fingerprints.bin");
  }



  ma_decoder_uninit(&decoder);
  
  return 0;
}