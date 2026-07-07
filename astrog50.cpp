#include <portaudio.h>
#include <sndfile.h>

#include <iostream>
#include <vector>
#include <atomic>
#include <thread>
#include <mutex>
#include <chrono>
#include <cstring>

class AudioRecorder {
public:
    AudioRecorder(int deviceIndex, int sampleRate, int channels)
        : deviceIndex(deviceIndex),
          sampleRate(sampleRate),
          channels(channels),
          stream(nullptr),
          recording(false) {}

    ~AudioRecorder() {
        stop();
    }

    bool start() {
        PaError err = Pa_Initialize();
        if (err != paNoError) {
            logPaError("Pa_Initialize failed", err);
            return false;
        }

        if (deviceIndex < 0 || deviceIndex >= Pa_GetDeviceCount()) {
            std::cerr << "Invalid device index\n";
            return false;
        }

        PaStreamParameters inputParams{};
        inputParams.device = deviceIndex;
        inputParams.channelCount = channels;
        inputParams.sampleFormat = paInt16;
        inputParams.suggestedLatency =
            Pa_GetDeviceInfo(deviceIndex)->defaultLowInputLatency;

        err = Pa_OpenStream(
            &stream,
            &inputParams,
            nullptr,
            sampleRate,
            512,
            paClipOff,
            &AudioRecorder::paCallback,
            this
        );

        if (err != paNoError) {
            logPaError("Pa_OpenStream failed", err);
            return false;
        }

        err = Pa_StartStream(stream);
        if (err != paNoError) {
            logPaError("Pa_StartStream failed", err);
            return false;
        }

        recording.store(true);
        std::cout << "[INFO] Recording started\n";
        return true;
    }

    void stop() {
        if (!recording.load()) return;

        recording.store(false);

        if (stream) {
            Pa_StopStream(stream);
            Pa_CloseStream(stream);
            stream = nullptr;
        }

        Pa_Terminate();
        std::cout << "[INFO] Recording stopped\n";
    }

    void wait(int durationSeconds) {
        int elapsed = 0;
        while (recording.load() &&
              (durationSeconds == 0 || elapsed < durationSeconds)) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            elapsed++;
            std::cout << "[INFO] " << elapsed << "s recorded\n";
        }
    }

    bool saveToFile(const std::string& filename) {
        std::lock_guard<std::mutex> lock(bufferMutex);

        if (audioBuffer.empty()) {
            std::cerr << "No audio captured!\n";
            return false;
        }

        SF_INFO sfInfo{};
        sfInfo.samplerate = sampleRate;
        sfInfo.channels = channels;
        sfInfo.format = SF_FORMAT_WAV | SF_FORMAT_PCM_16;

        SNDFILE* file = sf_open(filename.c_str(), SFM_WRITE, &sfInfo);
        if (!file) {
            std::cerr << "Failed to open output file\n";
            return false;
        }

        sf_count_t frames = audioBuffer.size() / channels;

        sf_writef_short(file, audioBuffer.data(), frames);
        sf_close(file);

        std::cout << "[INFO] Saved " << frames << " frames to " << filename << "\n";
        return true;
    }

    static void listDevices() {
        Pa_Initialize();
        int count = Pa_GetDeviceCount();

        for (int i = 0; i < count; i++) {
            const PaDeviceInfo* info = Pa_GetDeviceInfo(i);
            std::cout << "Device " << i << ": " << info->name << "\n";
        }

        Pa_Terminate();
    }

private:
    int deviceIndex;
    int sampleRate;
    int channels;

    PaStream* stream;
    std::atomic<bool> recording;

    std::vector<short> audioBuffer;
    std::mutex bufferMutex;

    static int paCallback(const void* input,
                          void*,
                          unsigned long frameCount,
                          const PaStreamCallbackTimeInfo*,
                          PaStreamCallbackFlags,
                          void* userData) {
        auto* self = static_cast<AudioRecorder*>(userData);

        if (!self->recording.load()) return paComplete;
        if (!input) return paContinue;

        const short* in = static_cast<const short*>(input);

        {
            std::lock_guard<std::mutex> lock(self->bufferMutex);
            self->audioBuffer.insert(
                self->audioBuffer.end(),
                in,
                in + frameCount * self->channels
            );
        }

        return paContinue;
    }

    static void logPaError(const std::string& msg, PaError err) {
        std::cerr << msg << ": " << Pa_GetErrorText(err) << "\n";
    }
};

int main() {
    constexpr int SAMPLE_RATE = 48000;
    constexpr int CHANNELS = 1;
    constexpr int DURATION = 10;

    std::cout << "=== Audio Capture Pipeline ===\n";

    AudioRecorder::listDevices();

    int deviceIndex;
    std::cout << "Select input device index: ";
    std::cin >> deviceIndex;

    AudioRecorder recorder(deviceIndex, SAMPLE_RATE, CHANNELS);

    if (!recorder.start()) {
        std::cerr << "Failed to start recording\n";
        return 1;
    }

    recorder.wait(DURATION);
    recorder.stop();

    recorder.saveToFile("output.wav");

    return 0;
}
