#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include <clap/clap.h>
#include <array>
#include <atomic>
#include <memory>
#include <vector>

// ======================================================================
// Loads a native .clap binary (ChameleonConsole.clap) directly via the
// CLAP entry point - no wrapper formats (VST3/AU) are involved.
class ClapSharedLibrary {
public:
    bool load(const juce::File& clapFile);
    ~ClapSharedLibrary();
    const clap_plugin_entry_t* getEntry() const { return entry; }
    const clap_plugin_factory_t* getFactory() const { return factory; }
    bool isLoaded() const { return factory != nullptr; }
private:
    juce::DynamicLibrary dynLib;
    const clap_plugin_entry_t* entry = nullptr;
    const clap_plugin_factory_t* factory = nullptr;
};

// ======================================================================
// Empirical physical-pixels-per-logical-pixel of a peer's native window,
// derived by comparing the native window's client rect with the peer
// component's logical size. Reliable on any display scale configuration.
double getPeerPixelScale(juce::ComponentPeer* peer);

// ======================================================================
// Wraps one native .clap plugin instance: audio processing (mono per
// channel strip), parameter get/set (for stereo-link polling), CLAP
// state save/load and native GUI embedding.
class ClapStripInstance : private juce::AsyncUpdater {
public:
    static constexpr int NumParams = 15; // Chameleon Console has 15 parameters

    ClapStripInstance(const clap_plugin_factory_t* factory, const char* pluginId);
    ~ClapStripInstance() override;

    bool isValid() const { return plugin != nullptr; }

    void prepareToPlay(double sampleRate, uint32_t maxFrames);
    void releaseResources();
    void processMono(float* channelData, uint32_t numFrames);

    // Parameter & state access
    void setParameter(clap_id paramId, double value);
    double getParameter(clap_id paramId) const;
    // Index-based access using the plugin's actual declared parameter IDs
    // (ChameleonConsole does not use IDs 0..N - they must be enumerated)
    void setParameterByIndex(int paramIndex, double value);
    double getParameterByIndex(int paramIndex) const;
    std::array<double, NumParams> getAllParameters() const;
    int getNumDeclaredParams() const { return static_cast<int>(paramIds.size()); }
    // Deliver pending parameter events (e.g. Console era) immediately via a
    // 0-frame process() call. Safe: the plugin's DSP early-exits on null
    // ports. With pumpGui=true it then calls plugin->on_main_thread() so the
    // strip repaints with the new era artwork (call from the message thread).
    void flushParameters(bool pumpGui);
    // Ask the strip to repaint itself (plugin->on_main_thread -> InvalidateRect).
    // Main thread only. Needed because events may already have been applied
    // by the audio thread (which cannot pump the GUI) - without an explicit
    // pump the artwork would stay stale even though the value has changed.
    void pumpGui();
    juce::MemoryBlock getState() const;
    void setState(const void* data, size_t size);

    // Native GUI embedding
    bool createGui(void* nativeParentHandle);
    void destroyGui();
    void setGuiVisible(bool visible);
    void setGuiSize(uint32_t width, uint32_t height);

    // Channel strip status (Bypass / Mute / Solo)
    std::atomic<bool> bypassed { false };
    std::atomic<bool> muted    { false };
    std::atomic<bool> soloed   { false };

    // Host callbacks + pending parameter events (fed into the next process call)
    clap_host_t hostStruct{};
    std::vector<std::pair<clap_id, double>> pendingParamEvents;
    juce::CriticalSection paramLock;
    std::vector<clap_id> paramIds; // actual CLAP param IDs in declared order

    // Called by the static hostRequestCallback (any thread): schedules
    // plugin->on_main_thread() on the JUCE message thread, which the
    // ChameleonConsole GUI uses to pump repaints (knob drags, VU).
    void requestHostCallback() { triggerAsyncUpdate(); }

    // Serializes every plugin->process() call (audio rendering, event
    // flushing, state save/load) per strip. Try-locks only, so a saturated
    // audio thread can never stall the message thread.
    juce::CriticalSection processLock;

private:
    void handleAsyncUpdate() override {
        if (plugin) plugin->on_main_thread(plugin);
    }

    // Requires processLock to be held by the caller
    void processAudio(float* channelData, uint32_t numFrames);

    const clap_plugin_t* plugin = nullptr;
    const clap_plugin_params_t* extParams = nullptr;
    const clap_plugin_state_t* extState = nullptr;
    const clap_plugin_gui_t* extGui = nullptr;
    bool isActivated = false;
    bool guiCreated = false;
};

// ======================================================================
// JUCE Component that hosts the native Win32/Cocoa/X11 CLAP view,
// locked at its position inside the console desk container.
class ClapStripViewComponent : public juce::Component,
                                private juce::ComponentMovementWatcher {
public:
    ClapStripViewComponent(ClapStripInstance& stripInstance, int width, int height);
    ~ClapStripViewComponent() override;

    void parentHierarchyChanged() override;
    void visibilityChanged() override;
    void componentMovedOrResized(bool wasMoved, bool wasResized) override;
    void componentPeerChanged() override;
    void componentVisibilityChanged() override;

private:
    void attachNativeView();
    void updateNativeBounds();
    void detachNativeView();

    ClapStripInstance& strip;
    void* childNativeView = nullptr; // HWND (Win32), NSView* (macOS), Window (X11)
    bool attached = false;
};
