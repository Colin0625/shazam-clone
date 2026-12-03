
#include "miniaudio.h"


#include <iostream>
#include <fstream>
#include <vector>
#include <unordered_map>
#include <cstdint>
#include <stdexcept>
#include <chrono>
#include <atomic>
#include <algorithm>
#include <thread>
#include <cstring>
#include <complex>
#include <cstdlib>
#include <iomanip>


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




struct MicrophoneBuffer {
  std::vector<float> samples;
  std::atomic<size_t> samplesRecorded{0};
};

void microphone_callback(
    ma_device* device,
    void* output,
    const void* input,
    ma_uint32 frameCount
) {
  if (input == nullptr) {
    return;
  }

  auto* buffer =
      static_cast<MicrophoneBuffer*>(device->pUserData);

  const float* audio = static_cast<const float*>(input);

  size_t recorded = buffer->samplesRecorded.load();

  size_t incomingSamples =
      static_cast<size_t>(frameCount) * device->capture.channels;

  size_t remainingSamples =
      buffer->samples.size() - recorded;

  size_t samplesToCopy =
      std::min(incomingSamples, remainingSamples);

  std::memcpy(
      buffer->samples.data() + recorded,
      audio,
      samplesToCopy * sizeof(float)
  );

  buffer->samplesRecorded.store(recorded + samplesToCopy);
}


std::vector<float> record_microphone(int seconds) {
  if (seconds <= 0) {
    throw std::invalid_argument("Invalid recording duration");
  }

  constexpr int RECORD_SAMPLE_RATE = 44100;
  constexpr int CHANNELS = 2;

  MicrophoneBuffer buffer;

  buffer.samples.resize(
      static_cast<size_t>(seconds) *
      RECORD_SAMPLE_RATE * CHANNELS
  );

  ma_device_config config =
      ma_device_config_init(ma_device_type_capture);

  config.capture.format = ma_format_f32;
  config.capture.channels = CHANNELS;
  config.sampleRate = RECORD_SAMPLE_RATE;
  config.dataCallback = microphone_callback;
  config.pUserData = &buffer;

  ma_device device;

  if (ma_device_init(nullptr, &config, &device) != MA_SUCCESS) {
    throw std::runtime_error("Failed to initialize microphone");
  }

  std::cout << "Listening for " << seconds
            << " seconds..." << std::endl;

  if (ma_device_start(&device) != MA_SUCCESS) {
    ma_device_uninit(&device);
    throw std::runtime_error("Failed to start microphone");
  }

  auto deadline = std::chrono::steady_clock::now()
                  + std::chrono::seconds(seconds + 5);

  // Wait until the recording buffer is full
  while (buffer.samplesRecorded.load() < buffer.samples.size()) {
    if (std::chrono::steady_clock::now() > deadline) {
      ma_device_uninit(&device);
      throw std::runtime_error("Microphone capture timed out");
    }

    std::this_thread::sleep_for(
        std::chrono::milliseconds(10)
    );
  }

  ma_device_uninit(&device);

  std::cout << "Recording complete. Captured "
            << buffer.samplesRecorded.load()
            << " samples.\n";

  return std::move(buffer.samples);
} 


struct HashEntry {
  uint32_t songID;
  uint32_t anchorTime;
};

using FingerprintDB = 
    std::unordered_map<uint32_t, std::vector<HashEntry>>;


FingerprintDB load_fingerprints(const std::string& filename) {
  FingerprintDB database;

  std::ifstream file(filename, std::ios::binary);

  if (!file) {
    throw std::runtime_error("Failed to open " + filename);
  }

  uint32_t hash;
  uint32_t songID;
  uint32_t anchorTime;

  size_t totalFingerprints = 0;

  while (true) {
    file.read(
      reinterpret_cast<char*>(&hash),
      sizeof(hash)
    );

    // Reached the end of the file cleanly
    if (file.eof() && file.gcount() == 0) {
      break;
    }

    if (!file) {
      throw std::runtime_error("Failed to read hash");
    }

    file.read(
      reinterpret_cast<char*>(&songID),
      sizeof(songID)
    );

    file.read(
      reinterpret_cast<char*>(&anchorTime),
      sizeof(anchorTime)
    );

    if (!file) {
      throw std::runtime_error("Incomplete fingerprint record");
    }

    database[hash].push_back({songID, anchorTime});

    totalFingerprints++;
  }

  std::cout << "Total fingerprints: "
            << totalFingerprints << '\n';

  std::cout << "Unique hashes: "
            << database.size() << '\n';

  return database;
}


















struct Fingerprint {
  uint32_t hash;
  uint32_t songID;
  uint32_t anchorTime;
};



struct Peak {
  size_t time;
  size_t frequency;
  float magnitude;
};  




struct MatchResult {
  uint32_t songID = 0;
  int64_t offset = 0;
  size_t votes = 0;
  size_t secondBestVotes = 0;
  bool found = false;
};




MatchResult match_fingerprints(
    const FingerprintDB& database,
    const std::vector<Fingerprint>& query
) {
  constexpr int OFFSET_TOLERANCE = 1;
  constexpr size_t MIN_MATCHES = 8;

  // Song ID -> time offset -> vote count
  std::unordered_map<
      uint32_t,
      std::unordered_map<int64_t, size_t>
  > votes;

  // Look up every query fingerprint
  for (const Fingerprint& fp : query) {

    auto it = database.find(fp.hash);

    if (it == database.end()) {
      continue;
    }

    // Iterate through all occurrences of this hash
    for (const HashEntry& entry : it->second) {

      int64_t offset =
          static_cast<int64_t>(entry.anchorTime) -
          static_cast<int64_t>(fp.anchorTime);

      votes[entry.songID][offset]++;
    }
  }

  MatchResult result;

  // Find the strongest alignment for each song
  for (const auto& [songID, histogram] : votes) {

    size_t bestSongVotes = 0;
    int64_t bestSongOffset = 0;

    for (const auto& [offset, count] : histogram) {

      size_t totalVotes = count;

      // Include matches with slightly different offsets
      for (int d = -OFFSET_TOLERANCE;
           d <= OFFSET_TOLERANCE; d++) {

        if (d == 0) {
          continue;
        }

        auto neighbor = histogram.find(offset + d);

        if (neighbor != histogram.end()) {
          totalVotes += neighbor->second;
        }
      }

      if (totalVotes > bestSongVotes) {
        bestSongVotes = totalVotes;
        bestSongOffset = offset;
      }
    }

    std::cout << "Song " << songID
              << ": " << bestSongVotes
              << " aligned matches\n";

    // Compare this song against the best song so far
    if (bestSongVotes > result.votes) {

      result.secondBestVotes = result.votes;
      result.votes = bestSongVotes;
      result.songID = songID;
      result.offset = bestSongOffset;

    } else if (bestSongVotes > result.secondBestVotes) {

      result.secondBestVotes = bestSongVotes;
    }
  }

  result.found =
      result.votes >= MIN_MATCHES &&
      result.votes > result.secondBestVotes;

  return result;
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


std::vector<float> downsample_2_channels(int factor, std::vector<float>& audioSamples) {
  int output_sample_count = audioSamples.size()/2/factor;

  std::vector<float> res(output_sample_count*2);

  for (int i{}; i < output_sample_count; i++) {
    res[i*2] = audioSamples[i*factor*2];
    res[i*2 +1] = audioSamples[(i*factor*2)+1];
  }

  return res;
}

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
























std::vector<Fingerprint> process_recording(
    std::vector<float>& audioSamples
) {
  constexpr float CUTOFF = 5000.0f;
  constexpr int BIQUAD_COUNT = 4;
  constexpr int INPUT_SAMPLE_RATE = 44100;
  constexpr int DOWNSAMPLE_FACTOR = 4;

  // Apply the same low-pass filter as the database
  for (int i = 0; i < BIQUAD_COUNT; i++) {

    BiquadLowPass left(CUTOFF, INPUT_SAMPLE_RATE);
    BiquadLowPass right(CUTOFF, INPUT_SAMPLE_RATE);

    for (size_t j = 0; j < audioSamples.size(); j += 2) {
      audioSamples[j] =
          left.processSample(audioSamples[j]);

      audioSamples[j + 1] =
          right.processSample(audioSamples[j + 1]);
    }
  }

  // Downsample to 11025 Hz
  std::vector<float> downsampled =
      downsample_2_channels(
          DOWNSAMPLE_FACTOR, audioSamples
      );

  // Generate the spectrogram
  std::vector<std::vector<float>> spectrogram =
      create_spectrogram(downsampled);

  // Generate the constellation map
  std::vector<Peak> constellation =
      create_constellation_map(spectrogram);

  // Generate fingerprints
  return create_fingerprints(constellation, 0);
}











std::vector<float> extract_audio_clip(
    const std::string& filename,
    int startSeconds,
    int durationSeconds
) {
  constexpr int RATE = 44100;
  constexpr int CHANNELS = 2;

  ma_decoder decoder;

  ma_decoder_config config =
    ma_decoder_config_init(ma_format_f32, 2, 44100);

  if (ma_decoder_init_file(
      filename.c_str(), &config, &decoder
  ) != MA_SUCCESS) {
      throw std::runtime_error("Failed to decode audio");
  }

  // Align the clip with the original FFT window grid.
  constexpr int INPUT_HOP = HOP_SIZE * 4;

  ma_uint64 startFrame =
      static_cast<ma_uint64>(startSeconds) * RATE;

  // startFrame = (startFrame / INPUT_HOP) * INPUT_HOP;

  if (ma_decoder_seek_to_pcm_frame(&decoder, startFrame)
      != MA_SUCCESS) {
    ma_decoder_uninit(&decoder);
    throw std::runtime_error("Failed to seek");
  }

  ma_uint64 framesToRead =
      static_cast<ma_uint64>(durationSeconds) * RATE;

  std::vector<float> samples(framesToRead * CHANNELS);

  ma_uint64 framesRead = 0;

  ma_result result = ma_decoder_read_pcm_frames(
      &decoder,
      samples.data(),
      framesToRead,
      &framesRead
  );

  ma_decoder_uninit(&decoder);

  if (result != MA_SUCCESS && result != MA_AT_END) {
    throw std::runtime_error("Failed to read audio");
  }

  samples.resize(framesRead * CHANNELS);

  return samples;
}



void save_recording(const std::vector<float>& samples) {
  ma_encoder encoder;

  ma_encoder_config config = ma_encoder_config_init(
    ma_encoding_format_wav,
    ma_format_f32,
    2,
    44100
  );

  if (ma_encoder_init_file("recording.wav", &config,
                           &encoder) != MA_SUCCESS) {
    throw std::runtime_error("Failed to create WAV file");
  }

  ma_uint64 framesWritten = 0;

  ma_result result = ma_encoder_write_pcm_frames(
    &encoder,
    samples.data(),
    samples.size() / 2,
    &framesWritten
  );

  ma_encoder_uninit(&encoder);

  if (result != MA_SUCCESS ||
      framesWritten != samples.size() / 2) {
    throw std::runtime_error("Failed to write recording");
  }
}
































int main() {
  try {

    FingerprintDB database =
        load_fingerprints("fingerprints.bin");

    while (true) {

      std::cout << "\nPress Enter to recognize a song...";
      std::cin.get();

      // Capture five seconds of audio
      std::vector<float> recording =
          record_microphone(5);

      // std::vector<float> recording =
      //   extract_audio_clip("BackToYou.mp3", 30, 5);


    save_recording(recording);

      auto start = std::chrono::steady_clock::now();

      // Generate query fingerprints
      std::vector<Fingerprint> query =
          process_recording(recording);

      std::cout << "Query fingerprints: "
                << query.size() << '\n';

      // Search the fingerprint database
      MatchResult match =
          match_fingerprints(database, query);

      auto end = std::chrono::steady_clock::now();

      double elapsed =
          std::chrono::duration<double, std::milli>(
              end - start
          ).count();

      if (match.found) {

        double songPosition =
            static_cast<double>(match.offset)
            * HOP_SIZE / SAMPLE_RATE;

        std::cout << "\n========================\n";
        std::cout << "SONG FOUND\n";
        std::cout << "Song ID: " << match.songID << '\n';
        std::cout << "Aligned matches: "
                  << match.votes << '\n';
        std::cout << "Second best: "
                  << match.secondBestVotes << '\n';
        std::cout << "Song position: "
                  << songPosition << " seconds\n";
        std::cout << "Processing time: "
                  << elapsed << " ms\n";
        std::cout << "========================\n";

      } else {

        std::cout << "No confident match found.\n";
        std::cout << "Best score: "
                  << match.votes << '\n';
      }
    }

  } catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
  }

  return 0;
}