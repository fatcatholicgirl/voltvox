#include "AudioEngine.h"
#include "Plugins/PluginHost.h"

namespace
{
juce::String timeStampName()
{
    return juce::Time::getCurrentTime().formatted ("%Y%m%d_%H%M%S");
}

float resampleLinear (const juce::AudioBuffer<float>& src, int ch, double srcPos)
{
    const int n = src.getNumSamples();
    if (n <= 1) return 0.0f;
    if (srcPos < 0.0 || srcPos > (double) (n - 1))
        return 0.0f;
    const int i0 = (int) srcPos;
    const int i1 = juce::jmin (i0 + 1, n - 1);
    const float frac = (float) (srcPos - (double) i0);
    const auto* d = src.getReadPointer (ch);
    return d[i0] + frac * (d[i1] - d[i0]);
}
}

AudioEngine::AudioEngine (PluginHost& hostToUse) : host (hostToUse) {}

AudioEngine::~AudioEngine()
{
    deviceManager.removeAudioCallback (this);
    deviceManager.closeAudioDevice();
}

void AudioEngine::initialise()
{
    deviceManager.initialiseWithDefaultDevices (1, 2);
    selectVoltDevice();

    if (auto* dev = deviceManager.getCurrentAudioDevice())
    {
        // default to a low-latency buffer if the device allows it
        auto rates = dev->getAvailableSampleRates();
        if (rates.contains (48000.0))
            setSampleRate (48000.0);
        const auto sizes = dev->getAvailableBufferSizes();
        if (sizes.contains (128))
            setBufferSize (128);
    }

    deviceManager.addAudioCallback (this);
}

juce::StringArray AudioEngine::getOutputDeviceNames() const
{
    juce::StringArray names;
    if (auto* dev = deviceManager.getCurrentAudioDevice())
        juce::ignoreUnused (dev);
    auto& dm = const_cast<juce::AudioDeviceManager&> (deviceManager);
    for (auto* type : dm.getAvailableDeviceTypes())
    {
        type->scanForDevices();
        for (const auto& n : type->getDeviceNames (false))
            if (! names.contains (n))
                names.add (n);
    }
    return names;
}

bool AudioEngine::selectVoltDevice()
{
    juce::StringArray names = getOutputDeviceNames();
    juce::String volt;
    for (const auto& n : names)
        if (n.containsIgnoreCase ("Volt"))
        {
            volt = n;
            break;
        }
    if (volt.isEmpty())
        return false;

    auto setup = deviceManager.getAudioDeviceSetup();
    setup.outputDeviceName = volt;
    setup.inputDeviceName = volt;
    setup.useDefaultInputChannels = false;
    setup.useDefaultOutputChannels = false;
    setup.inputChannels.clear();
    setup.inputChannels.setBit (inputChannel.load() < 8 ? inputChannel.load() : 0);
    setup.outputChannels.clear();
    setup.outputChannels.setBit (0);
    setup.outputChannels.setBit (1);
    if (setup.sampleRate <= 0) setup.sampleRate = 48000.0;
    if (setup.bufferSize <= 0) setup.bufferSize = 128;
    const auto err = deviceManager.setAudioDeviceSetup (setup, true);
    if (err.isNotEmpty())
    {
        if (onStatusMessage) onStatusMessage ("Volt device setup: " + err);
        return false;
    }
    return true;
}

void AudioEngine::setOutputDevice (const juce::String& name)
{
    auto setup = deviceManager.getAudioDeviceSetup();
    setup.outputDeviceName = name;
    setup.inputDeviceName = name;
    setup.useDefaultInputChannels = false;
    setup.inputChannels.clear();
    setup.inputChannels.setBit (juce::jlimit (0, 7, inputChannel.load()));
    setup.useDefaultOutputChannels = false;
    setup.outputChannels.clear();
    setup.outputChannels.setBit (0);
    setup.outputChannels.setBit (1);
    deviceManager.setAudioDeviceSetup (setup, true);
}

void AudioEngine::setInputChannel (int channelIndex)
{
    inputChannel = juce::jlimit (0, 15, channelIndex);
    auto setup = deviceManager.getAudioDeviceSetup();
    setup.useDefaultInputChannels = false;
    setup.inputChannels.clear();
    setup.inputChannels.setBit (inputChannel.load());
    if (setup.inputDeviceName.isNotEmpty())
    {
        deviceManager.setAudioDeviceSetup (setup, true);
        deviceManager.restartLastAudioDevice();
    }
    updateInputChannelMap();
}

void AudioEngine::setBufferSize (int samples)
{
    auto setup = deviceManager.getAudioDeviceSetup();
    if (setup.bufferSize == samples) return;
    setup.bufferSize = samples;
    deviceManager.setAudioDeviceSetup (setup, true);
}

void AudioEngine::setSampleRate (double rate)
{
    auto setup = deviceManager.getAudioDeviceSetup();
    if (std::abs (setup.sampleRate - rate) < 1.0) return;
    setup.sampleRate = rate;
    deviceManager.setAudioDeviceSetup (setup, true);
}

double AudioEngine::getLatencyMs() const
{
    if (auto* dev = deviceManager.getCurrentAudioDevice())
        return (dev->getOutputLatencyInSamples() + dev->getInputLatencyInSamples()) * 1000.0 / juce::jmax (1.0, dev->getCurrentSampleRate());
    return 0.0;
}

void AudioEngine::audioDeviceAboutToStart (juce::AudioIODevice* device)
{
    prepareInternal (device->getCurrentSampleRate(), device->getCurrentBufferSizeSamples());
    updateInputChannelMap (device);
    deviceReady = true;
}

void AudioEngine::updateInputChannelMap (juce::AudioIODevice* device)
{
    if (device == nullptr)
        device = deviceManager.getCurrentAudioDevice();

    if (device == nullptr)
    {
        // no device open (or between restarts): assume a single packed input = the selected one
        inputCallbackIndex = 0;
        return;
    }

    const int physical = inputChannel.load();
    const auto active = device->getActiveInputChannels();
    if (physical < 0 || physical >= 64 || ! active[physical])
    {
        inputCallbackIndex = -1;
        return;
    }

    int packed = 0;
    for (int i = 0; i < physical; ++i)
        if (active[i])
            ++packed;

    inputCallbackIndex = packed;
}

void AudioEngine::audioDeviceStopped()
{
    deviceReady = false;
}

void AudioEngine::prepareInternal (double sr, int maxBlock)
{
    currentSampleRate = sr;
    currentBlockSize = juce::jmax (64, maxBlock);
    sampleRate = sr;
    blockSize = currentBlockSize;

    vocalChain.prepare (sr, currentBlockSize, 2);
    monitorChain.prepare (sr, currentBlockSize, 2);
    vocalChain.setParams (chainParams);
    monitorChain.setParams (chainParams);
    vocalStutter.prepare (sr, 2, 12);
    beatStutter.prepare (sr, 2, 12);
    host.getRack().prepare (sr, currentBlockSize);

    vocalBuf.setSize (2, currentBlockSize, false, true, true);
    monitorBuf.setSize (2, currentBlockSize, false, true, true);
    beatBuf.setSize (2, currentBlockSize, false, true, true);
    beatBufReady = beatBuf.getNumSamples() >= currentBlockSize;

    // re-render beat at the new rate if needed: stored beat is at the previous rate
    const int cap = (int) (sr * kMaxRecordSeconds);
    if (recBuffer.getNumSamples() < cap)
        recBuffer.setSize (1, cap, false, true, true);
    recCapacity = cap;

    // reload the beat from disk at the new sample rate if we have a source file
    if (beatFile.isNotEmpty())
    {
        const auto f = beatFile;
        beatFile = {};
        loadBeat (f);
    }
    // takes keep their own length; playback resamples if the take rate differs
    // (takes are stored at the rate they were recorded at)
}

void AudioEngine::audioDeviceIOCallbackWithContext (const float* const* in, int numIn,
                                                    float* const* out, int numOut, int n,
                                                    const juce::AudioIODeviceCallbackContext&)
{
    processBlock (in, numIn, out, numOut, n);
}

void AudioEngine::processBlock (const float* const* in, int numIn, float* const* out, int numOut, int n)
{
    if (numOut <= 0) return;
    const int outCh = juce::jmin (2, numOut);
    for (int c = 0; c < numOut; ++c)
        juce::FloatVectorOperations::clear (out[c], n);

    const double sr = currentSampleRate;
    const double bpm = tempo.load();

    // ------------------------- input / monitoring -------------------------
    float inPeakLocal = 0.0f;
    // The Core Audio backend packs only the enabled inputs, so the selected physical input
    // (e.g. input 2) arrives at the index computed in updateInputChannelMap(), not at inputChannel.
    const int inCh = inputCallbackIndex.load();
    const bool hasInput = (numIn > 0 && in != nullptr && inCh >= 0 && inCh < numIn && in[inCh] != nullptr);

    if (hasInput)
    {
        for (int i = 0; i < n; ++i)
            inPeakLocal = juce::jmax (inPeakLocal, std::fabs (in[inCh][i]));
    }

    if (hasInput && monitor.load() && ! exporting && n <= monitorBuf.getNumSamples())
    {
        for (int i = 0; i < n; ++i)
        {
            const float s = in[inCh][i];
            monitorBuf.setSample (0, i, s);
            monitorBuf.setSample (1, i, s);
        }
        monitorChain.process (monitorBuf.getArrayOfWritePointers(), 2, n);
        for (int c = 0; c < outCh; ++c)
            juce::FloatVectorOperations::add (out[c], monitorBuf.getReadPointer (c), n);
        inputPeak = juce::jmax (inPeakLocal, monitorBuf.getMagnitude (0, n) * 0.5f);
    }
    else
    {
        inputPeak = inPeakLocal;
    }

    // ------------------------- recording capture -------------------------
    if (recording.load() && hasInput && n <= recBuffer.getNumSamples())
    {
        const int wp = recWritePos.load();
        if (wp + n <= recCapacity.load())
        {
            auto* dst = recBuffer.getWritePointer (0);
            for (int i = 0; i < n; ++i)
                dst[wp + i] = in[inCh][i];
            recWritePos = wp + n;
        }
        else
        {
            // Five-minute buffer is full: keep the samples already captured and
            // let the UI stop the take. Further input is not recorded.
            recordLimitReached = true;
        }
    }

    // ------------------------- transport playback -------------------------
    // Offline export renders the timeline even when the live transport is stopped.
    if (playing.load() || recording.load() || exporting.load())
    {
        const int64_t pos = positionSamples.load();
        const juce::ScopedTryLock takeLk (contentLock);
        const bool haveContent = takeLk.isLocked();

        bool vocalSilent = true;
        if (vocalBuf.getNumSamples() >= n)
        {
            vocalBuf.clear();
            const int sel = selectedTake.load();
            if (haveContent && sel >= 0 && sel < (int) takes.size() && takes[(size_t) sel] != nullptr)
            {
                const auto& src = takes[(size_t) sel]->audio;
                const double srcRate = takeSampleRate[sel];
                const double ratio = srcRate > 1.0 ? srcRate / sr : 1.0;
                if (src.getNumSamples() > 0)
                {
                    for (int i = 0; i < n; ++i)
                    {
                        const double sp = (double) (pos + i) * ratio;
                        if (sp >= 0.0 && sp < (double) src.getNumSamples())
                        {
                            const float s = resampleLinear (src, 0, sp);
                            vocalBuf.setSample (0, i, s);
                            vocalBuf.setSample (1, i, s);
                            vocalSilent = false;
                        }
                    }
                }
            }
        }

        // vocal processing: chain -> chop/stutter -> inserts
        // Always run the chain while the transport is moving so delay and reverb
        // tails keep ringing after the dry vocal goes silent.
        const vv::ChopPattern pattern = chopPattern.load();
        if (vocalBuf.getNumSamples() >= n)
        {
            vocalChain.process (vocalBuf.getArrayOfWritePointers(), 2, n);
            vocalStutter.setBypass (false);
            const double beatPos = (double) pos / sr * bpm / 60.0;
            if ((chopTarget.load() & 1) != 0)
                vocalStutter.process (vocalBuf.getArrayOfWritePointers(), 2, n, beatPos, bpm, pattern);
            host.getRack().process (vocalBuf, 0, n);
            vocalSilent = false;
        }

        // beat playback + beat chop
        if (beatBufReady && haveContent && n <= beatBuf.getNumSamples())
        {
            beatBuf.clear();
            const int64_t beatLen = beatNumSamples.load();
            if (beatLen > 0)
            {
                for (int i = 0; i < n; ++i)
                {
                    int64_t idx = pos + i;
                    if (idx >= beatLen)
                        idx = loopEnabled.load() ? (idx % beatLen) : idx;       // loop the beat naturally
                    if (idx >= beatLen) break;
                    if (idx >= 0 && idx < beatLen)
                    {
                        beatBuf.setSample (0, i, beat.getSample (0, (int) idx));
                        beatBuf.setSample (1, i, beat.getSample (1, (int) idx));
                    }
                }
            }
            const double beatPos = (double) pos / sr * bpm / 60.0;
            if ((chopTarget.load() & 2) != 0)
                beatStutter.process (beatBuf.getArrayOfWritePointers(), 2, n, beatPos, bpm, pattern);
        }

        // mix
        const float vg = vocalGain.load() * 0.9f;
        const float bg = beatGain.load() * 0.8f;
        for (int i = 0; i < n; ++i)
        {
            float l = 0.0f, r = 0.0f;
            if (! vocalSilent) { l += vocalBuf.getSample (0, i) * vg; r += vocalBuf.getSample (1, i) * vg; }
            if (beatBufReady)  { l += beatBuf.getSample (0, i) * bg;  r += beatBuf.getSample (1, i) * bg;  }
            if (outCh == 1) out[0][i] += 0.5f * (l + r);
            else { out[0][i] += l; out[1][i] += r; }
        }

        // metronome
        if (metronome.load() && ! exporting)
        {
            static const double clickDecay = 0.996;
            const double samplesPerBeat = sr * 60.0 / bpm;
            for (int i = 0; i < n; ++i)
            {
                const double absPos = (double) (pos + i);
                const double phase = std::fmod (absPos, samplesPerBeat) / samplesPerBeat;
                if (absPos >= 0 && phase < 0.02)
                {
                    const bool downbeat = ((int64_t) (absPos / samplesPerBeat)) % 4 == 0;
                    const float amp = downbeat ? 0.35f : 0.22f;
                    const float s = amp * std::sin ((float) (phase * samplesPerBeat * 2.0 * 3.14159265 * (downbeat ? 2000.0 : 1500.0) / sr));
                    for (int c = 0; c < juce::jmin (2, numOut); ++c) out[c][i] += s;
                }
            }
            juce::ignoreUnused (clickDecay);
        }
        // advance transport
        int64_t newPos = pos + n;
        if (loopEnabled.load() && ! recording.load())
        {
            const int64_t ls = (int64_t) (loopStartSec.load() * sr);
            const int64_t le = (int64_t) (loopEndSec.load() * sr);
            if (le > ls && newPos >= le)
                newPos = ls + ((newPos - le) % (le - ls));
        }
        positionSamples = newPos;
    }
    else
    {
        // idle: nothing to render
    }

    // ------------------------- master limiter -------------------------
    float peak = 0.0f;
    const float ceiling = 0.97f;
    for (int i = 0; i < n; ++i)
    {
        float l = outCh > 0 ? out[0][i] : 0.0f;
        float r = outCh > 1 ? out[1][i] : l;
        float a = juce::jmax (std::fabs (l), std::fabs (r));
        if (a > masterEnv)
            masterEnv = a;                                    // instant attack
        else
            masterEnv = masterEnv * 0.9995f + a * 0.0005f;    // slow release
        float g = masterEnv > ceiling ? ceiling / masterEnv : 1.0f;
        l *= g; r *= g;
        l = juce::jlimit (-1.0f, 1.0f, l);
        r = juce::jlimit (-1.0f, 1.0f, r);
        if (outCh > 0) out[0][i] = l;
        if (outCh > 1) out[1][i] = r;
        peak = juce::jmax (peak, juce::jmax (std::fabs (l), std::fabs (r)));
    }
    masterEnv = juce::jmax (masterEnv, 1.0e-6f);
    outputPeak = peak;
}

// ---------------------------------------------------------------- transport
void AudioEngine::play()
{
    if (recording.load()) { playing = true; return; }
    playing = true;
}

void AudioEngine::stop()
{
    const bool wasRecording = recording.load();
    if (wasRecording)
    {
        recording = false;
        finaliseRecording();
    }
    playing = false;
}

void AudioEngine::setRecording (bool shouldRecord)
{
    if (shouldRecord == recording.load()) return;
    if (shouldRecord)
    {
        if (! deviceReady.load())
        {
            if (onStatusMessage) onStatusMessage ("No audio device ready");
            return;
        }
        recWritePos = 0;
        recordLimitReached = false;
        recording = true;
        playing = true;
    }
    else
    {
        recording = false;
        finaliseRecording();
    }
}

void AudioEngine::finaliseRecording()
{
    const int n = recWritePos.load();
    recWritePos = 0;
    if (n < 64)
    {
        if (onStatusMessage) onStatusMessage (vv::utf8 ("Recording too short — take discarded"));
        return;
    }
    auto take = std::make_unique<Take>();
    take->name = "Take " + juce::String (takes.size() + 1);
    take->audio.setSize (1, n);
    take->audio.copyFrom (0, 0, recBuffer, 0, 0, n);

    // save the take as 32-bit float WAV
    auto dir = juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("VoltVox/Takes");
    dir.createDirectory();
    auto f = dir.getChildFile (take->name.replaceCharacter (' ', '_') + "_" + timeStampName() + ".wav");
    juce::WavAudioFormat wav;
    if (auto out = f.createOutputStream())
    {
        std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (out.release(), currentSampleRate, 1, 32, {}, 0));
        if (w != nullptr)
        {
            w->writeFromAudioSampleBuffer (take->audio, 0, n);
            take->file = f.getFullPathName();
        }
    }

    {
        const juce::ScopedLock sl (contentLock);
        takes.push_back (std::move (take));
        takeSampleRate.push_back (currentSampleRate);
        takeCount = (int) takes.size();
        selectedTake = (int) takes.size() - 1;
    }
    if (onTakesChanged) onTakesChanged();
    if (onRecordStopped) onRecordStopped();
    if (onStatusMessage) onStatusMessage ("Recorded take " + juce::String (takeCount.load()) + " (" + juce::String (n / currentSampleRate, 2) + " s)");
}

void AudioEngine::setPositionSeconds (double seconds)
{
    positionSamples = (int64_t) (juce::jmax (0.0, seconds) * currentSampleRate);
    vocalStutter.reset();
    beatStutter.reset();
}

double AudioEngine::getPositionSeconds() const
{
    return (double) positionSamples.load() / juce::jmax (1.0, sampleRate.load());
}

void AudioEngine::setLoop (bool enabled, double startSec, double endSec)
{
    loopStartSec = juce::jmax (0.0, startSec);
    loopEndSec = juce::jmax (startSec + 0.1, endSec);
    loopEnabled = enabled;
}

double AudioEngine::getBeatPhase() const
{
    const double spb = 60.0 / juce::jmax (1.0, tempo.load());
    const double t = getPositionSeconds();
    return std::fmod (t / spb, 4.0) / 4.0;
}

// ---------------------------------------------------------------- content
bool AudioEngine::loadBeat (const juce::File& file)
{
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (file));
    if (reader == nullptr)
    {
        if (onStatusMessage) onStatusMessage ("Unsupported audio file: " + file.getFileName());
        return false;
    }
    const int64_t srcLen = (int64_t) reader->lengthInSamples;
    const int srcCh = juce::jmax (1, (int) reader->numChannels);
    juce::AudioBuffer<float> src (srcCh, (int) srcLen);
    reader->read (&src, 0, (int) srcLen, 0, true, true);

    const double ratio = reader->sampleRate / currentSampleRate;
    const int dstLen = juce::jmax (1, (int) (srcLen / ratio));
    juce::AudioBuffer<float> dst (2, dstLen);
    dst.clear();
    for (int c = 0; c < 2; ++c)
    {
        const int sc = juce::jmin (c, srcCh - 1);
        auto* d = dst.getWritePointer (c);
        const auto* s = src.getReadPointer (sc);
        for (int i = 0; i < dstLen; ++i)
        {
            const double sp = i * ratio;
            const int i0 = (int) sp;
            if (i0 + 1 < srcLen)
            {
                const float frac = (float) (sp - (double) i0);
                d[i] = s[i0] + frac * (s[i0 + 1] - s[i0]);
            }
        }
    }
    {
        const juce::ScopedLock sl (contentLock);
        beat = std::move (dst);
        beatNumSamples = beat.getNumSamples();
        beatLoaded = beat.getNumSamples() > 0;
        beatFile = file.getFullPathName();
    }
    // default loop region = the beat length
    return true;
}

void AudioEngine::clearBeat()
{
    const juce::ScopedLock sl (contentLock);
    beat.setSize (0, 0);
    beatLoaded = false;
    beatNumSamples = 0;
    beatFile = {};
}

double AudioEngine::getBeatLengthSeconds() const
{
    return (double) beatNumSamples.load() / juce::jmax (1.0, sampleRate.load());
}

const juce::AudioBuffer<float>& AudioEngine::getTake (int index) const
{
    static juce::AudioBuffer<float> empty;
    const juce::ScopedLock sl (contentLock);
    if (index < 0 || index >= (int) takes.size()) return empty;
    return takes[(size_t) index]->audio;
}

juce::String AudioEngine::getTakeName (int index) const
{
    const juce::ScopedLock sl (contentLock);
    if (index < 0 || index >= (int) takes.size()) return {};
    return takes[(size_t) index]->name;
}

double AudioEngine::getTakeLengthSeconds (int index) const
{
    const juce::ScopedLock sl (contentLock);
    if (index < 0 || index >= (int) takes.size()) return 0.0;
    return (double) takes[(size_t) index]->audio.getNumSamples() / juce::jmax (1.0, takeSampleRate[(size_t) index]);
}

void AudioEngine::removeTake (int index)
{
    {
        const juce::ScopedLock sl (contentLock);
        if (index < 0 || index >= (int) takes.size()) return;
        takes.erase (takes.begin() + index);
        takeSampleRate.erase (takeSampleRate.begin() + index);
        takeCount = (int) takes.size();
        selectedTake = juce::jlimit (-1, (int) takes.size() - 1, selectedTake.load());
        if (selectedTake >= index && selectedTake > -1) selectedTake = selectedTake - 1;
        if (takes.empty()) selectedTake = -1;
    }
    if (onTakesChanged) onTakesChanged();
}

bool AudioEngine::addTakeFromFile (const juce::File& file)
{
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (file));
    if (reader == nullptr || reader->lengthInSamples <= 0)
        return false;
    const int len = (int) juce::jmin<int64_t> (reader->lengthInSamples, (int64_t) (currentSampleRate * 880.0));
    auto take = std::make_unique<Take>();
    take->name = file.getFileNameWithoutExtension();
    take->file = file.getFullPathName();
    take->audio.setSize (1, len);
    // read into a temporary stereo buffer and mix down
    juce::AudioBuffer<float> tmp ((int) juce::jmax (1u, reader->numChannels), len);
    reader->read (&tmp, 0, len, 0, true, true);
    take->audio.clear();
    for (int c = 0; c < tmp.getNumChannels(); ++c)
        for (int i = 0; i < len; ++i)
            take->audio.addSample (0, i, tmp.getSample (c, i) / (float) tmp.getNumChannels());
    const double fileRate = reader->sampleRate;
    {
        const juce::ScopedLock sl (contentLock);
        takes.push_back (std::move (take));
        takeSampleRate.push_back (fileRate);
        takeCount = (int) takes.size();
        selectedTake = (int) takes.size() - 1;
    }
    if (onTakesChanged) onTakesChanged();
    return true;
}

void AudioEngine::clearTakes()
{
    {
        const juce::ScopedLock sl (contentLock);
        takes.clear();
        takeSampleRate.clear();
        takeCount = 0;
        selectedTake = -1;
    }
    if (onTakesChanged) onTakesChanged();
}

std::vector<juce::String> AudioEngine::getTakeFiles() const
{
    const juce::ScopedLock sl (contentLock);
    std::vector<juce::String> out;
    for (const auto& t : takes)
        out.push_back (t->file);
    return out;
}

void AudioEngine::selectTake (int index)
{
    selectedTake = juce::jlimit (-1, (int) takes.size() - 1, index);
    vocalStutter.reset();
}

void AudioEngine::renameTake (int index, const juce::String& newName)
{
    const juce::ScopedLock sl (contentLock);
    if (index >= 0 && index < (int) takes.size())
        takes[(size_t) index]->name = newName;
}

// ---------------------------------------------------------------- processing params
void AudioEngine::setChopPattern (const vv::ChopPattern& p, int target)
{
    chopPattern.store (p);
    chopTarget = target;
}

void AudioEngine::setSlices (int which, const std::vector<int>& onsets)
{
    const juce::ScopedLock sl (sliceLock);
    if (which == 0) slicesVox = onsets; else slicesBeat = onsets;
}

std::vector<int> AudioEngine::getSlices (int which) const
{
    const juce::ScopedLock sl (sliceLock);
    return which == 0 ? slicesVox : slicesBeat;
}

float AudioEngine::getVocalReductionDb() const
{
    return vocalChain.getCompGainReductionDb();
}

// ---------------------------------------------------------------- offline bounce
bool AudioEngine::exportMix (const juce::File& outFile, double fromSec, double toSec, bool includeVocal)
{
    if (toSec <= fromSec)
        return false;

    exporting = true;
    deviceManager.removeAudioCallback (this);

    const auto savedPos = positionSamples.load();
    const bool savedLoop = loopEnabled.load();
    loopEnabled = false;
    positionSamples = (int64_t) (fromSec * currentSampleRate);

    const int total = (int) ((toSec - fromSec) * currentSampleRate);
    juce::AudioBuffer<float> render (2, total);
    render.clear();

    vocalChain.reset();
    vocalStutter.reset();
    beatStutter.reset();
    masterEnv = 1.0f;

    const float savedVocalGain = vocalGain.load();
    if (! includeVocal)
        vocalGain = 0.0f;

    const double sr = currentSampleRate;
    juce::AudioBuffer<float> block (2, currentBlockSize);
    int done = 0;
    while (done < total)
    {
        const int n = juce::jmin (currentBlockSize, total - done);
        float* outs[2] = { block.getWritePointer (0), block.getWritePointer (1) };
        for (int c = 0; c < 2; ++c)
            juce::FloatVectorOperations::clear (outs[c], n);
        processBlock (nullptr, 0, outs, 2, n);
        for (int c = 0; c < 2; ++c)
            render.copyFrom (c, done, block, c, 0, n);
        done += n;
        positionSamples = (int64_t) (fromSec * sr) + done;
    }
    vocalGain = savedVocalGain;

    // restore
    positionSamples = savedPos;
    loopEnabled = savedLoop;
    vocalChain.reset();
    vocalStutter.reset();
    beatStutter.reset();
    exporting = false;
    deviceManager.addAudioCallback (this);

    auto out = outFile.createOutputStream();
    if (out == nullptr)
        return false;
    outFile.deleteFile();
    out = outFile.createOutputStream();
    if (out == nullptr)
        return false;

    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (out.release(), sr, 2, 24, {}, 0));
    if (writer == nullptr)
        return false;
    return writer->writeFromAudioSampleBuffer (render, 0, total);
}

bool AudioEngine::exportVocalPrint (const juce::File& outFile)
{
    const int sel = selectedTake.load();
    if (sel < 0 || sel >= (int) takes.size())
        return false;
    const double len = getTakeLengthSeconds (sel);
    if (len <= 0.0)
        return false;
    return exportMix (outFile, 0.0, len, true);
}
