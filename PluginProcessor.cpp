#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <cmath>

ChameleonRackProcessor::ChameleonRackProcessor()
    : AudioProcessor(BusesProperties()
        .withInput("Input", juce::AudioChannelSet::discreteChannels(MaxStrips))
        .withOutput("Output", juce::AudioChannelSet::discreteChannels(MaxStrips)))
{
    locateAndLoadClapBinary();
    loadRackStrips(24); // Starts directly as a 24-channel console (up to 32 in the UI)
}

ChameleonRackProcessor::~ChameleonRackProcessor() {
    const juce::ScopedLock sl(rackLock);
    strips.clear();
}

void ChameleonRackProcessor::locateAndLoadClapBinary() {
    juce::Array<juce::File> searchDirs;
#if JUCE_WINDOWS
    searchDirs.add(juce::File("C:\\Program Files\\Common Files\\CLAP"));
    searchDirs.add(juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
                       .getSiblingFile("Local/Programs/Common/CLAP"));
#elif JUCE_MAC
    searchDirs.add(juce::File("/Library/Audio/Plug-Ins/CLAP"));
    searchDirs.add(juce::File::getSpecialLocation(juce::File::userHomeDirectory)
                       .getChildFile("Library/Audio/Plug-Ins/CLAP"));
#elif JUCE_LINUX
    searchDirs.add(juce::File::getSpecialLocation(juce::File::userHomeDirectory)
                       .getChildFile(".clap"));
    searchDirs.add(juce::File("/usr/lib/clap"));
    searchDirs.add(juce::File("/usr/local/lib/clap"));
#endif

    // Search recursively (the installer puts ChameleonConsole.clap inside a
    // "ChameleonConsole" subfolder), and only load files whose name matches,
    // so we never clap_entry->init() unrelated plugins (u-he, Surge, ...).
    for (const auto& dir : searchDirs) {
        if (!dir.exists()) continue;
        const auto flags = static_cast<juce::File::TypesOfFileToFind>(
            juce::File::findFiles | juce::File::findDirectories);
        for (const auto& file : dir.findChildFiles(flags, true, "*")) {
            // .clap is a file on Windows/Linux, a bundle directory on macOS
            if (!file.hasFileExtension(".clap")) continue;
            if (!file.getFileName().containsIgnoreCase("chameleonconsole")) continue;

            if (clapLib.load(file)) {
                auto* factory = clapLib.getFactory();
                if (!factory) continue;
                const uint32_t count = factory->get_plugin_count(factory);
                for (uint32_t i = 0; i < count; ++i) {
                    if (const auto* desc = factory->get_plugin_descriptor(factory, i)) {
                        if (juce::String(desc->id).equalsIgnoreCase("com.smallbutfine.chameleonconsole")
                            || juce::String(desc->name).equalsIgnoreCase("Chameleon Console")) {
                            chameleonPluginId = desc->id;
                            return;
                        }
                    }
                }
            }
        }
    }
}

void ChameleonRackProcessor::loadRackStrips(int numStrips) {
    numStrips = juce::jlimit(1, MaxStrips, numStrips);
    const juce::ScopedLock sl(rackLock);
    strips.clear();
    if (!clapLib.isLoaded() || chameleonPluginId.isEmpty()) return;

    const double sr = getSampleRate() > 0.0 ? getSampleRate() : 48000.0;
    const uint32_t bs = static_cast<uint32_t>(getBlockSize() > 0 ? getBlockSize() : 512);

    for (int i = 0; i < numStrips; ++i) {
        auto inst = std::make_unique<ClapStripInstance>(clapLib.getFactory(),
                                                        chameleonPluginId.toRawUTF8());
        if (inst->isValid()) {
            inst->prepareToPlay(sr, bs);
            strips.push_back(std::move(inst));
        }
    }
    refreshParamCache();
}

void ChameleonRackProcessor::setGlobalConsoleEra(int eraIndex) {
    const juce::ScopedLock sl(rackLock);
    const double eraVal = static_cast<double>(juce::jlimit(0, 16, eraIndex));
    for (size_t i = 0; i < strips.size(); ++i) {
        strips[i]->setParameterByIndex(0, eraVal); // Declared param index 0 = Console (era)
        lastParamCache[i][0] = eraVal;
    }
}

void ChameleonRackProcessor::setPairLinked(int pairIndex, bool linked) {
    if (pairIndex < 0 || pairIndex >= MaxStrips / 2) return;
    const juce::ScopedLock sl(rackLock);
    pairLinked[static_cast<size_t>(pairIndex)] = linked;
    if (linked) {
        const int leftIdx = pairIndex * 2;
        const int rightIdx = leftIdx + 1;
        if (auto* left = getStrip(leftIdx)) {
            if (auto* right = getStrip(rightIdx)) {
                auto vals = left->getAllParameters();
                for (int p = 0; p < ClapStripInstance::NumParams; ++p) {
                    right->setParameterByIndex(p, vals[static_cast<size_t>(p)]);
                }
                lastParamCache[static_cast<size_t>(leftIdx)] = vals;
                lastParamCache[static_cast<size_t>(rightIdx)] = vals;
            }
        }
    }
}

bool ChameleonRackProcessor::isPairLinked(int pairIndex) const {
    if (pairIndex < 0 || pairIndex >= MaxStrips / 2) return false;
    return pairLinked[static_cast<size_t>(pairIndex)];
}

void ChameleonRackProcessor::refreshParamCache() {
    for (size_t i = 0; i < strips.size(); ++i) {
        lastParamCache[i] = strips[i]->getAllParameters();
    }
}

void ChameleonRackProcessor::syncLinkedPairs() {
    const juce::ScopedTryLock sl(rackLock);
    if (!sl.isLocked()) return;
    const int numPairs = static_cast<int>(strips.size()) / 2;
    for (int pair = 0; pair < numPairs; ++pair) {
        if (!pairLinked[static_cast<size_t>(pair)]) continue;
        const size_t leftIdx = static_cast<size_t>(pair * 2);
        const size_t rightIdx = leftIdx + 1;

        auto leftVals = strips[leftIdx]->getAllParameters();
        auto rightVals = strips[rightIdx]->getAllParameters();

        for (size_t p = 0; p < ClapStripInstance::NumParams; ++p) {
            const bool leftChanged  = std::abs(leftVals[p]  - lastParamCache[leftIdx][p])  > 0.0001;
            const bool rightChanged = std::abs(rightVals[p] - lastParamCache[rightIdx][p]) > 0.0001;

            if (leftChanged) {
                strips[rightIdx]->setParameterByIndex(static_cast<int>(p), leftVals[p]);
                rightVals[p] = leftVals[p];
            } else if (rightChanged) {
                strips[leftIdx]->setParameterByIndex(static_cast<int>(p), rightVals[p]);
                leftVals[p] = rightVals[p];
            }
        }
        lastParamCache[leftIdx] = leftVals;
        lastParamCache[rightIdx] = rightVals;
    }
}

ClapStripInstance* ChameleonRackProcessor::getStrip(int index) const {
    if (index >= 0 && index < static_cast<int>(strips.size()))
        return strips[static_cast<size_t>(index)].get();
    return nullptr;
}

void ChameleonRackProcessor::prepareToPlay(double sampleRate, int samplesPerBlock) {
    const juce::ScopedLock sl(rackLock);
    for (auto& strip : strips) {
        strip->prepareToPlay(sampleRate, static_cast<uint32_t>(samplesPerBlock));
    }
}

void ChameleonRackProcessor::releaseResources() {
    const juce::ScopedLock sl(rackLock);
    for (auto& strip : strips) {
        strip->releaseResources();
    }
}

bool ChameleonRackProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    return layouts.getMainInputChannelSet().size() <= MaxStrips &&
           layouts.getMainInputChannelSet() == layouts.getMainOutputChannelSet();
}

void ChameleonRackProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) {
    juce::ScopedNoDenormals noDenormals;
    const juce::ScopedTryLock sl(rackLock);
    if (!sl.isLocked()) return;

    const uint32_t numSamples = static_cast<uint32_t>(buffer.getNumSamples());
    const int count = juce::jmin(buffer.getNumChannels(), static_cast<int>(strips.size()));

    // Check if any channel is soloed
    bool anySolo = false;
    for (int ch = 0; ch < count; ++ch) {
        if (strips[static_cast<size_t>(ch)]->soloed.load(std::memory_order_relaxed)) {
            anySolo = true;
            break;
        }
    }

    for (int ch = 0; ch < count; ++ch) {
        auto* strip = strips[static_cast<size_t>(ch)].get();
        float* channelPtr = buffer.getWritePointer(ch);
        const bool isBypassed = strip->bypassed.load(std::memory_order_relaxed);
        const bool isMuted    = strip->muted.load(std::memory_order_relaxed);
        const bool isSoloed   = strip->soloed.load(std::memory_order_relaxed);

        // Run DSP unless bypassed
        if (!isBypassed) {
            strip->processMono(channelPtr, numSamples);
        }

        // Mute / solo silencing after DSP
        if (isMuted || (anySolo && !isSoloed)) {
            juce::FloatVectorOperations::clear(channelPtr, static_cast<int>(numSamples));
        }
    }
}

void ChameleonRackProcessor::getStateInformation(juce::MemoryBlock& destData) {
    const juce::ScopedLock sl(rackLock);
    juce::ValueTree root("ChameleonClapRackState");
    root.setProperty("numStrips", static_cast<int>(strips.size()), nullptr);

    for (size_t pair = 0; pair < pairLinked.size(); ++pair) {
        root.setProperty("link_" + juce::String(static_cast<int>(pair)),
                         pairLinked[pair], nullptr);
    }

    for (size_t i = 0; i < strips.size(); ++i) {
        auto mb = strips[i]->getState();
        juce::ValueTree child("Strip");
        child.setProperty("index", static_cast<int>(i), nullptr);
        child.setProperty("bypass", strips[i]->bypassed.load(), nullptr);
        child.setProperty("mute", strips[i]->muted.load(), nullptr);
        child.setProperty("solo", strips[i]->soloed.load(), nullptr);
        child.setProperty("state", mb.toBase64Encoding(), nullptr);
        root.appendChild(child, nullptr);
    }

    if (auto xml = root.createXml())
        copyXmlToBinary(*xml, destData);
}

void ChameleonRackProcessor::setStateInformation(const void* data, int sizeInBytes) {
    auto xml = getXmlFromBinary(data, sizeInBytes);
    if (!xml) return;
    auto root = juce::ValueTree::fromXml(*xml);

    const int count = root.getProperty("numStrips", 24);
    loadRackStrips(count);

    const juce::ScopedLock sl(rackLock);
    for (size_t pair = 0; pair < pairLinked.size(); ++pair) {
        pairLinked[pair] = root.getProperty("link_" + juce::String(static_cast<int>(pair)), false);
    }

    for (int i = 0; i < root.getNumChildren(); ++i) {
        auto child = root.getChild(i);
        const int idx = child.getProperty("index", -1);
        if (auto* strip = getStrip(idx)) {
            strip->bypassed.store(static_cast<bool>(child.getProperty("bypass", false)));
            strip->muted.store(static_cast<bool>(child.getProperty("mute", false)));
            strip->soloed.store(static_cast<bool>(child.getProperty("solo", false)));

            juce::MemoryBlock mb;
            if (mb.fromBase64Encoding(child.getProperty("state").toString())) {
                strip->setState(mb.getData(), static_cast<size_t>(mb.getSize()));
            }
        }
    }
    refreshParamCache();
}

juce::AudioProcessorEditor* ChameleonRackProcessor::createEditor() {
    return new ChameleonRackEditor(*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new ChameleonRackProcessor();
}
