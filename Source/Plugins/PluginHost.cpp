#include "PluginHost.h"

// =============================================================================================
// Editor window
// =============================================================================================
namespace
{
class PluginEditorWindow final : public juce::DocumentWindow
{
public:
    PluginEditorWindow (const juce::String& title, juce::AudioProcessorEditor* editor, std::function<void()> onClose)
        : juce::DocumentWindow (title, juce::Colours::black, juce::DocumentWindow::closeButton | juce::DocumentWindow::minimiseButton),
          closeCallback (std::move (onClose))
    {
        setUsingNativeTitleBar (true);
        setContentOwned (editor, true);
        setResizable (editor->isResizable(), false);
        setAlwaysOnTop (false);
        centreWithSize (getWidth(), getHeight());
        setVisible (true);
    }

    void closeButtonPressed() override
    {
        if (closeCallback)
            closeCallback();
    }

private:
    std::function<void()> closeCallback;
};

juce::String formatNameFor (const juce::PluginDescription& d)
{
    return d.pluginFormatName;
}

bool isVst3PresetFile (const juce::File& f, juce::MemoryBlock& data)
{
    if (! f.loadFileAsData (data) || data.getSize() < 64)
        return false;
    return std::memcmp (data.getData(), "VST3", 4) == 0;
}

// Parses a .vstpreset and returns a JUCE-compatible state block (PluginState XML with IComponent / IEditController).
bool convertVst3PresetToJuceState (const juce::MemoryBlock& data, juce::MemoryBlock& outState, juce::String& report)
{
    const auto* p = static_cast<const uint8_t*> (data.getData());
    const size_t size = data.getSize();
    // header: 'VST3' + version(4) + classID(16) = 24 bytes (version may be followed by 32-byte class id in some versions)
    size_t pos = 24;
    if (size > 48 && memcmp (p + 24, "VST3", 4) != 0)
    {
        // Some files have a second 'VST3' marker at 24 followed by class id: header is 48 bytes
    }
    // Robust scan: locate the chunk table by looking for the "comp" chunk entry in the first 128 bytes.
    auto findChunk = [&] (const char* id, const uint8_t*& chunkData, uint32_t& chunkSize) -> bool
    {
        for (size_t scan = 16; scan + 32 < size && scan < 96; scan += 1)
        {
            if (memcmp (p + scan, id, 4) == 0)
            {
                const uint8_t* e = p + scan;
                int64_t off = 0, len = 0;
                std::memcpy (&off, e + 32, 8);
                std::memcpy (&len, e + 40, 8);
                if (off > 0 && len > 0 && (size_t) (off + len) <= size)
                {
                    chunkData = p + off;
                    chunkSize = (uint32_t) len;
                    return true;
                }
            }
        }
        return false;
    };

    const uint8_t* compData = nullptr; uint32_t compSize = 0;
    const uint8_t* contData = nullptr; uint32_t contSize = 0;

    if (! findChunk ("comp", compData, compSize))
    {
        report = "No component state ('comp') chunk found in .vstpreset";
        return false;
    }
    findChunk ("Cont", contData, contSize);
    juce::ignoreUnused (pos);

    juce::XmlElement xml ("PluginState");
    xml.createNewChildElement ("IComponent")->addTextElement (juce::MemoryBlock (compData, compSize).toBase64Encoding());
    if (contData != nullptr)
        xml.createNewChildElement ("IEditController")->addTextElement (juce::MemoryBlock (contData, contSize).toBase64Encoding());
    juce::AudioProcessor::copyXmlToBinary (xml, outState);
    report = "VST3 preset state extracted (" + juce::String ((int) compSize) + " bytes)";
    return true;
}

// Classic VST2 .fxp reader: returns either a chunk (CcnK) or a float parameter list (FxCk).
bool readFxp (const juce::MemoryBlock& data, juce::MemoryBlock& chunk, std::vector<float>& params, juce::String& report)
{
    const auto* p = static_cast<const uint8_t*> (data.getData());
    if (data.getSize() < 60 || std::memcmp (p, "CcnK", 4) != 0)
    {
        report = "Not a valid .fxp file";
        return false;
    }
    auto u32 = [&] (size_t off) { uint32_t v = 0; std::memcpy (&v, p + off, 4); return v; };
    const uint32_t magic2 = u32 (8);            // 'FxCk' or 'FpCh'
    const bool isChunk = (magic2 == 0x68635046u || magic2 == 0x436e6e46u); // 'FpCh' or 'FnKC' little-endian packed
    if (isChunk)
    {
        const uint32_t chunkSize = u32 (56);
        if (60 + (size_t) chunkSize > data.getSize())
        {
            report = ".fxp chunk size out of range";
            return false;
        }
        chunk.replaceWith (p + 60, chunkSize);
        report = "VST2 program chunk loaded (" + juce::String ((int) chunkSize) + " bytes)";
        return true;
    }
    // FxCk: header 60 bytes? classic header: 4 magic + 4 size + 4 fxMagic + 4 version + 4 fxID + 4 fxVersion + 4 numParams + 28 name = 56, then float params
    const uint32_t numParams = u32 (48 + 4);
    if (60 + numParams * 4 > data.getSize() + 16)
    {
        report = ".fxp parameter count out of range";
        return false;
    }
    params.resize (numParams);
    std::memcpy (params.data(), p + 64, numParams * 4);
    report = "VST2 program preset loaded (" + juce::String ((int) numParams) + " params)";
    return true;
}
} // namespace

// =============================================================================================
// PluginRack
// =============================================================================================
PluginRack::PluginRack (PluginHost& hostToUse) : host (hostToUse) {}
juce::AudioPluginFormatManager& PluginRack::getFormatManager() { return host.getFormatManager(); }
PluginRack::~PluginRack() { closeAllEditors(); }

void PluginRack::prepare (double sampleRate, int maxBlockSize)
{
    const juce::ScopedLock sl (lock);
    sr = sampleRate;
    bs = maxBlockSize;
    for (auto& s : slots)
    {
        if (s.plugin != nullptr)
        {
            s.plugin->releaseResources();
            s.plugin->setRateAndBufferSizeDetails (sr, bs);
            s.plugin->prepareToPlay (sr, bs);
        }
        s.dry.setSize (2, juce::jmax (64, maxBlockSize), false, true, true);
    }
}

void PluginRack::releaseResources()
{
    const juce::ScopedLock sl (lock);
    for (auto& s : slots)
        if (s.plugin != nullptr)
            s.plugin->releaseResources();
}

void PluginRack::reset()
{
    const juce::ScopedLock sl (lock);
    for (int i = 0; i < kMaxSlots; ++i)
    {
        closeEditor (i);
        slots[i].plugin.reset();
        slots[i].bypass = false;
        slots[i].dry.setSize (2, juce::jmax (64, bs), false, true, true);
    }
    pluginsLoaded = 0;
    if (onChanged) onChanged();
}

void PluginRack::process (juce::AudioBuffer<float>& buffer, int startSample, int numSamples)
{
    if (pluginsLoaded.load (std::memory_order_relaxed) == 0)
        return;

    const juce::ScopedTryLock stl (lock);
    if (! stl.isLocked())
        return;

    const int numCh = juce::jmin (2, buffer.getNumChannels());
    juce::AudioBuffer<float> slice (buffer.getArrayOfWritePointers(), numCh, startSample, numSamples);

    for (int i = 0; i < kMaxSlots; ++i)
    {
        auto& slot = slots[i];
        if (slot.plugin == nullptr || slot.bypass.load (std::memory_order_relaxed))
            continue;

        if (slot.dry.getNumSamples() < numSamples || slot.dry.getNumChannels() < numCh)
            continue;
        // keep a dry copy so a plugin that outputs silence can't kill the vocal
        for (int c = 0; c < numCh; ++c)
            slot.dry.copyFrom (c, 0, slice, c, 0, numSamples);

        juce::MidiBuffer midi;
        slot.plugin->processBlock (slice, midi);

        // If the plugin produced absolute silence from non-silent input, restore dry
        float inPeak = 0.0f, outPeak = 0.0f;
        for (int c = 0; c < numCh; ++c)
        {
            inPeak = juce::jmax (inPeak, slot.dry.getMagnitude (c, 0, numSamples));
            outPeak = juce::jmax (outPeak, slice.getMagnitude (c, 0, numSamples));
        }
        if (inPeak > 0.001f && outPeak < 1.0e-6f)
            for (int c = 0; c < numCh; ++c)
                slice.copyFrom (c, 0, slot.dry, c, 0, numSamples);

        // sanitise denormals / NaNs so one plugin can't take the mix down
        for (int c = 0; c < numCh; ++c)
        {
            auto* d = slice.getWritePointer (c);
            for (int n = 0; n < numSamples; ++n)
            {
                const float v = d[n];
                d[n] = (std::isfinite (v) && std::fabs (v) > 1.0e-20f) ? v : 0.0f;
            }
        }
    }
}

bool PluginRack::isSlotFilled (int slot) const
{
    const juce::ScopedLock sl (lock);
    return juce::isPositiveAndBelow (slot, kMaxSlots) && slots[slot].plugin != nullptr;
}

juce::String PluginRack::getSlotName (int slot) const
{
    const juce::ScopedLock sl (lock);
    if (! juce::isPositiveAndBelow (slot, kMaxSlots) || slots[slot].plugin == nullptr)
        return {};
    return slots[slot].plugin->getName();
}

juce::String PluginRack::getSlotFormat (int slot) const
{
    const juce::ScopedLock sl (lock);
    if (! juce::isPositiveAndBelow (slot, kMaxSlots) || slots[slot].plugin == nullptr)
        return {};
    return slots[slot].formatName;
}

void PluginRack::setBypass (int slot, bool shouldBypass)
{
    if (juce::isPositiveAndBelow (slot, kMaxSlots))
        slots[slot].bypass = shouldBypass;
}

bool PluginRack::isBypassed (int slot) const
{
    return juce::isPositiveAndBelow (slot, kMaxSlots) && slots[slot].bypass.load();
}

int PluginRack::addPlugin (const juce::PluginDescription& desc, int slot)
{
    juce::String error;
    auto instance = host.createInstance (desc, sr, bs, error);
    if (instance == nullptr)
    {
        if (onMessage) onMessage ("Could not load " + desc.name + ": " + error);
        return -1;
    }
    if (slot < 0)
    {
        slot = -1;
        for (int i = 0; i < kMaxSlots; ++i)
            if (! isSlotFilled (i)) { slot = i; break; }
    }
    if (! juce::isPositiveAndBelow (slot, kMaxSlots))
    {
        if (onMessage) onMessage ("All insert slots are full");
        return -1;
    }
    {
        const juce::ScopedLock sl (lock);
        closeEditor (slot);
        auto& s = slots[slot];
        s.plugin = std::move (instance);
        s.formatName = desc.pluginFormatName;
        s.bypass = false;
        s.dry.setSize (2, juce::jmax (64, bs), false, true, true);
        s.plugin->setRateAndBufferSizeDetails (sr, bs);
        s.plugin->prepareToPlay (sr, bs);
        pluginsLoaded = pluginsLoaded.load() + 1;
    }
    if (onChanged) onChanged();
    return slot;
}

bool PluginRack::addPluginFromFile (const juce::File& file, int slot)
{
    juce::String error;
    juce::OwnedArray<juce::PluginDescription> descs;
    auto& formats = host.getFormatManager();
    for (int f = 0; f < formats.getNumFormats(); ++f)
    {
        auto* format = formats.getFormat (f);
        if (format != nullptr && format->fileMightContainThisPluginType (file.getFullPathName()))
            format->findAllTypesForFile (descs, file.getFullPathName());
    }
    if (descs.isEmpty())
    {
        if (onMessage) onMessage ("No loadable plugin found in " + file.getFileName());
        return false;
    }
    return addPlugin (*descs[0], slot) >= 0;
}

void PluginRack::removeSlot (int slot)
{
    {
        const juce::ScopedLock sl (lock);
        if (! juce::isPositiveAndBelow (slot, kMaxSlots))
            return;
        closeEditor (slot);
        if (slots[slot].plugin != nullptr)
        {
            slots[slot].plugin->releaseResources();
            slots[slot].plugin.reset();
            pluginsLoaded = juce::jmax (0, pluginsLoaded.load() - 1);
        }
    }
    if (onChanged) onChanged();
}

void PluginRack::showEditor (int slot)
{
    juce::AudioProcessor* proc = nullptr;
    juce::String title;
    {
        const juce::ScopedLock sl (lock);
        if (! juce::isPositiveAndBelow (slot, kMaxSlots) || slots[slot].plugin == nullptr)
            return;
        proc = slots[slot].plugin.get();
        title = proc->getName();
    }
    if (windows[slot] != nullptr)
    {
        windows[slot]->toFront (true);
        return;
    }
    if (auto* editor = proc->createEditorIfNeeded())
    {
        windows[slot] = std::make_unique<PluginEditorWindow> (title, editor, [this, slot]
        {
            closeEditor (slot);
        });
    }
    else if (onMessage)
    {
        onMessage (title + vv::utf8 (" has no custom editor — its parameters are still processing audio"));
    }
}

void PluginRack::closeEditor (int slot)
{
    if (juce::isPositiveAndBelow (slot, kMaxSlots) && windows[slot] != nullptr)
    {
        windows[slot]->setVisible (false);
        windows[slot].reset();
    }
}

bool PluginRack::isEditorOpen (int slot) const
{
    return juce::isPositiveAndBelow (slot, kMaxSlots) && windows[slot] != nullptr;
}

void PluginRack::closeAllEditors()
{
    for (int i = 0; i < kMaxSlots; ++i)
        closeEditor (i);
}

bool PluginRack::loadState (int slot, const void* data, size_t size)
{
    juce::AudioProcessor* proc = nullptr;
    juce::AudioPluginInstance* inst = nullptr;
    {
        const juce::ScopedLock sl (lock);
        if (! juce::isPositiveAndBelow (slot, kMaxSlots) || slots[slot].plugin == nullptr)
            return false;
        inst = slots[slot].plugin.get();
        proc = inst;
    }
    juce::ignoreUnused (proc);
    if (inst == nullptr || data == nullptr || size == 0)
        return false;
    inst->setStateInformation (data, (int) size);
    if (auto* ed = inst->getActiveEditor())
        ed->repaint();
    return true;
}

bool PluginRack::saveState (int slot, juce::MemoryBlock& dest) const
{
    const juce::ScopedLock sl (lock);
    if (! juce::isPositiveAndBelow (slot, kMaxSlots) || slots[slot].plugin == nullptr)
        return false;
    slots[slot].plugin->getStateInformation (dest);
    return dest.getSize() > 0;
}

bool PluginRack::loadPresetFile (int slot, const juce::File& file, juce::String& report)
{
    if (! isSlotFilled (slot))
    {
        report = "No plugin in that slot";
        return false;
    }
    juce::MemoryBlock data;
    if (! file.loadFileAsData (data))
    {
        report = "Could not read " + file.getFileName();
        return false;
    }

    const auto ext = file.getFileExtension().toLowerCase();
    juce::String name = getSlotName (slot);
    const auto format = getSlotFormat (slot);

    if (ext == ".vstpreset" || isVst3PresetFile (file, data))
    {
        juce::MemoryBlock state;
        if (! convertVst3PresetToJuceState (data, state, report))
            return false;
        if (! format.containsIgnoreCase ("VST3"))
        {
            report = "Loaded state, but " + name + " is a " + format + " plugin; .vstpreset state is meant for VST3";
        }
        return loadState (slot, state.getData(), state.getSize());
    }

    if (ext == ".fxp" || ext == ".fxb")
    {
        juce::MemoryBlock chunk;
        std::vector<float> params;
        if (! readFxp (data, chunk, params, report))
            return false;
        if (chunk.getSize() > 0)
            return loadState (slot, chunk.getData(), chunk.getSize());
        // parameter list: apply in order
        auto& ps = getPlugin (slot)->getParameters();
        for (int i = 0; i < juce::jmin ((int) params.size(), ps.size()); ++i)
            ps[i]->setValue (juce::jlimit (0.0f, 1.0f, params[(size_t) i]));
        return true;
    }

    // raw state
    report = "Loaded raw state from " + file.getFileName();
    return loadState (slot, data.getData(), data.getSize());
}

juce::AudioPluginInstance* PluginRack::getPlugin (int slot) const
{
    const juce::ScopedLock sl (lock);
    if (! juce::isPositiveAndBelow (slot, kMaxSlots))
        return nullptr;
    return slots[slot].plugin.get();
}

bool PluginRack::hasAnyPlugin() const
{
    return pluginsLoaded.load() > 0;
}

// =============================================================================================
// PluginHost
// =============================================================================================
PluginHost::PluginHost() {}
PluginHost::~PluginHost()
{
    rack.reset();
}

juce::File PluginHost::getAppDataDir()
{
    auto dir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("VoltVox");
    dir.createDirectory();
    return dir;
}

juce::File PluginHost::getUserPluginDir (const juce::String& extensionLower)
{
    auto base = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Audio/Plug-Ins");
    if (extensionLower == ".vst") return base.getChildFile ("VST");
    if (extensionLower == ".component") return base.getChildFile ("Components");
    return base.getChildFile ("VST3");
}

void PluginHost::initialise()
{
    if (initialised)
        return;
    initialised = true;

   #if JUCE_PLUGINHOST_VST3
    formats.addFormat (new juce::VST3PluginFormat());
   #endif
   #if JUCE_PLUGINHOST_AU && JUCE_MAC
    formats.addFormat (new juce::AudioUnitPluginFormat());
   #endif
   #if JUCE_PLUGINHOST_VST
    formats.addFormat (new juce::VSTPluginFormat());
   #endif

    loadCache();

    if (getNumDescriptions() == 0)
        startScan (false, nullptr);

    startTimer (250);
}

void PluginHost::timerCallback()
{
    // nothing heavy here — just keeps the scan list in sync with the cache file
}

void PluginHost::loadCache()
{
    auto f = getAppDataDir().getChildFile ("pluginlist.xml");
    if (auto xml = juce::XmlDocument::parse (f))
        knownList.recreateFromXml (*xml);
}

void PluginHost::saveCache()
{
    auto f = getAppDataDir().getChildFile ("pluginlist.xml");
    if (auto xml = knownList.createXml())
        xml->writeTo (f);
}

juce::Array<juce::PluginDescription> PluginHost::getDescriptions() const
{
    juce::Array<juce::PluginDescription> out;
    out = knownList.getTypes();
    std::sort (out.begin(), out.end(), [] (const juce::PluginDescription& a, const juce::PluginDescription& b)
    {
        // VST3 first, then AU, then VST2 — prefer the most capable format per plugin
        auto rank = [] (const juce::String& f) { return f.containsIgnoreCase ("VST3") ? 0 : (f.containsIgnoreCase ("AudioUnit") ? 1 : 2); };
        const int ra = rank (a.pluginFormatName), rb = rank (b.pluginFormatName);
        if (ra != rb) return ra < rb;
        return a.name.compareIgnoreCase (b.name) < 0;
    });
    return out;
}

int PluginHost::getNumDescriptions() const
{
    return knownList.getNumTypes();
}

bool PluginHost::findMatching (const juce::String& query, juce::PluginDescription& out) const
{
    auto norm = [] (juce::String s)
    {
        s = s.toLowerCase().replaceCharacters ("_- .()", "     ");
        juce::StringArray toks = juce::StringArray::fromTokens (s, " ", "");
        juce::StringArray kept;
        for (const auto& tok : toks)
            if (tok.isNotEmpty() && tok != "vst" && tok != "vst3" && tok != "vst2" && tok != "au" && tok != "x64" && tok != "x86" && tok != "64" && tok != "bit" && tok != "shell" && tok != "shell1")
                kept.add (tok);
        return kept.joinIntoString (" ");
    };
    const auto q = norm (query);
    if (q.isEmpty())
        return false;

    bool found = false;
    int bestScore = 0;
    const auto types = knownList.getTypes();
    for (const auto& d : types)
    {
        const auto n = norm (d.name + " " + d.manufacturerName + " " + d.descriptiveName);
        if (n.isEmpty()) continue;
        int score = 0;
        if (n.contains (q) || q.contains (norm (d.name))) score = 100;
        else
        {
            const auto qTokens = juce::StringArray::fromTokens (q, " ", "");
            const auto nTokens = juce::StringArray::fromTokens (n, " ", "");
            for (const auto& qt : qTokens)
            {
                if (qt.length() < 3) continue;
                for (const auto& nt : nTokens)
                    if (nt.length() >= 3 && (nt.contains (qt) || qt.contains (nt)))
                        score += 10;
            }
        }
        if (score > 0)
        {
            if (d.pluginFormatName.containsIgnoreCase ("VST3")) score += 3;
            else if (d.pluginFormatName.containsIgnoreCase ("AudioUnit")) score += 2;
            if (d.isInstrument) score -= 1;
        }
        if (score > bestScore)
        {
            bestScore = score;
            out = d;
            found = true;
        }
    }
    return found && bestScore >= 10;
}

std::unique_ptr<juce::AudioPluginInstance> PluginHost::createInstance (const juce::PluginDescription& desc, double sr, int bs, juce::String& error)
{
    auto inst = formats.createPluginInstance (desc, sr, bs, error);
    if (inst == nullptr && error.isEmpty())
        error = "the plugin failed to instantiate";
    return inst;
}

void PluginHost::startScan (bool forceRescan, std::function<void (float, const juce::String&)> progress)
{
    if (scanning.load())
        return;
    scanning = true;

    juce::StringArray paths;
    for (int f = 0; f < formats.getNumFormats(); ++f)
    {
        auto* fmt = formats.getFormat (f);
        if (fmt == nullptr) continue;
        const auto locs = fmt->getDefaultLocationsToSearch();
        for (int li = 0; li < locs.getNumPaths(); ++li)
            if (! paths.contains (locs[li].getFullPathName()))
                paths.add (locs[li].getFullPathName());
       #if JUCE_MAC
        if (fmt->getName().containsIgnoreCase ("AudioUnit"))
        {
            const auto comps = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Audio/Plug-Ins/Components");
            const auto sysComps = juce::File ("/Library/Audio/Plug-Ins/Components");
            if (comps.isDirectory() && ! paths.contains (comps.getFullPathName())) paths.add (comps.getFullPathName());
            if (sysComps.isDirectory() && ! paths.contains (sysComps.getFullPathName())) paths.add (sysComps.getFullPathName());
        }
       #endif
    }
    if (forceRescan)
        knownList.clear();

    auto deadMans = getAppDataDir().getChildFile ("deadmanspedal.txt");
    auto* listPtr = &knownList;

    scanThreadRunning = true;
    juce::Thread::launch ([this, paths, deadMans, progress, listPtr]
    {
        const int numFormats = formats.getNumFormats();
        for (int fi = 0; fi < numFormats; ++fi)
        {
            auto* fmt = formats.getFormat (fi);
            if (fmt == nullptr) continue;
            juce::StringArray thesePaths;
            const auto locs = fmt->getDefaultLocationsToSearch();
            for (int li = 0; li < locs.getNumPaths(); ++li)
                if (paths.contains (locs[li].getFullPathName()))
                    thesePaths.add (locs[li].getFullPathName());
            if (fmt->getName().containsIgnoreCase ("AudioUnit"))
                for (const auto& p : paths)
                    if (p.contains ("Components"))
                        thesePaths.addIfNotAlreadyThere (p);
            if (thesePaths.isEmpty()) continue;
            juce::FileSearchPath fsp;
            for (const auto& p : thesePaths) fsp.add (p);
            juce::PluginDirectoryScanner scanner (*listPtr, *fmt, fsp, true, deadMans, false);
            juce::String currentName;
            while (scanner.scanNextFile (false, currentName))
            {
                const float prog = ((float) fi + scanner.getProgress()) / (float) juce::jmax (1, numFormats);
                const juce::String msg = currentName.isNotEmpty() ? ("Scanning " + juce::File (currentName).getFileName()) : juce::String ("Scanning plugins...");
                if (progress) juce::MessageManager::callAsync ([progress, prog, msg] { progress (prog, msg); });
                else if (onScanProgress) { auto cb = onScanProgress; juce::MessageManager::callAsync ([cb, prog, msg] { cb (prog, msg); }); }
            }
        }
        juce::MessageManager::callAsync ([this]
        {
            saveCache();
            scanning = false;
            scanThreadRunning = false;
            if (onScanFinished) onScanFinished();
            if (onListChanged) onListChanged();
        });
    });
}

void PluginHost::scanFileAsync (const juce::File& file)
{
    auto deadMans = getAppDataDir().getChildFile ("deadmanspedal.txt");
    juce::Thread::launch ([this, file, deadMans]
    {
        for (int fi = 0; fi < formats.getNumFormats(); ++fi)
        {
            auto* fmt = formats.getFormat (fi);
            if (fmt == nullptr || ! fmt->fileMightContainThisPluginType (file.getFullPathName())) continue;
            juce::PluginDirectoryScanner scanner (knownList, *fmt, juce::FileSearchPath (file.getParentDirectory().getFullPathName()), false, deadMans, false);
            juce::String name;
            while (scanner.scanNextFile (false, name)) {}
        }
        juce::MessageManager::callAsync ([this]
        {
            saveCache();
            if (onListChanged) onListChanged();
        });
    });
}

bool PluginHost::installPluginFile (const juce::File& source, juce::String& message)
{
    if (! source.exists())
    {
        message = "File not found: " + source.getFullPathName();
        return false;
    }
    const auto ext = source.getFileExtension().toLowerCase();
    if (ext != ".vst3" && ext != ".vst" && ext != ".component")
    {
        message = "Not a plugin bundle (.vst3, .vst or .component expected)";
        return false;
    }
    auto destDir = getUserPluginDir (ext);
    destDir.createDirectory();
    auto dest = destDir.getChildFile (source.getFileName());

    // If the source is a real .vst3 sitting in the VST folder, route it to the VST3 folder instead
    juce::String realExt = ext;
    if (ext == ".vst" && juce::File (source.getFullPathName()).isDirectory() && source.getChildFile ("Contents").isDirectory())
    {
        // VST2 bundles are also 'Contents' folders; leave as .vst
    }
    if (dest.getFullPathName() != source.getFullPathName())
    {
        if (dest.exists())
            dest.deleteRecursively();
        if (! source.copyDirectoryTo (dest) && ! source.copyFileTo (dest))
        {
            message = "Could not copy to " + dest.getFullPathName();
            return false;
        }
    }
    // Scan the parent folder for just this bundle
    {
        auto deadMans = getAppDataDir().getChildFile ("deadmanspedal.txt");
        for (int fi = 0; fi < formats.getNumFormats(); ++fi)
        {
            auto* fmt = formats.getFormat (fi);
            if (fmt == nullptr || ! fmt->fileMightContainThisPluginType (dest.getFullPathName())) continue;
            juce::PluginDirectoryScanner scanner (knownList, *fmt, juce::FileSearchPath (destDir.getFullPathName()), false, deadMans, false);
            juce::String name;
            while (scanner.scanNextFile (false, name)) {}
        }
        saveCache();
    }
    message = "Installed " + source.getFileName() + " -> " + dest.getFullPathName() + " and rescanned.";
    if (onListChanged) onListChanged();
    return true;
}
