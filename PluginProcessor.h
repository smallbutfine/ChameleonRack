#pragma once
#include "ClapStripHost.h"
#include <array>

class ChameleonRackProcessor : public juce::AudioProcessor {
public:
    static constexpr int MaxStrips = 32; // Raised to 32 channel strips (16 stereo pairs)

    ChameleonRackProcessor();
    ~ChameleonRackProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Chameleon Console Rack"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return "Default"; }
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // Rack management
    void loadRackStrips(int numStrips);
    void setGlobalConsoleEra(int eraIndex); // Parameter ID 0, values 0..16
    int getNumLoadedStrips() const { return static_cast<int>(strips.size()); }
    ClapStripInstance* getStrip(int index) const;
    bool isClapBinaryFound() const { return clapLib.isLoaded(); }

    // Stereo link for pairs (pair 0 = Ch 1+2, pair 1 = Ch 3+4, ...)
    void setPairLinked(int pairIndex, bool linked);
    bool isPairLinked(int pairIndex) const;
    void syncLinkedPairs(); // Called from the editor timer to mirror knob moves

private:
    ClapSharedLibrary clapLib;
    juce::String chameleonPluginId;
    // shared_ptr so the audio thread can take a snapshot under the lock and
    // keep the instances alive while rendering (the lock is never held during
    // DSP processing, so the UI thread is never starved by the audio thread)
    std::vector<std::shared_ptr<ClapStripInstance>> strips;
    std::array<bool, MaxStrips / 2> pairLinked {};
    std::array<std::array<double, ClapStripInstance::NumParams>, MaxStrips> lastParamCache {};
    juce::CriticalSection rackLock;
    // Set when the GUI of all strips must repaint (era switch, link mirror
    // applied by the audio thread's flush); consumed by syncLinkedPairs()
    std::atomic<bool> guiPumpNeeded { false };

    void locateAndLoadClapBinary();
    void refreshParamCache();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ChameleonRackProcessor)
};
