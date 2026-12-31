#include "ClapStripHost.h"

#if JUCE_WINDOWS
 #include <windows.h>
#elif JUCE_MAC
 #import <Cocoa/Cocoa.h>
#elif JUCE_LINUX
 #include <X11/Xlib.h>
#endif

namespace {
const void* CLAP_ABI hostGetExtension(const struct clap_host*, const char*) { return nullptr; }
void CLAP_ABI hostRequestRestart(const struct clap_host*) {}
void CLAP_ABI hostRequestProcess(const struct clap_host*) {}
void CLAP_ABI hostRequestCallback(const struct clap_host* h) {
    // The plugin asks us to call plugin->on_main_thread() on the main
    // thread (used by its GUI to pump repaints). May come from any thread.
    if (h && h->host_data)
        static_cast<ClapStripInstance*>(h->host_data)->requestHostCallback();
}

// CLAP event list for sending parameter changes (e.g., Console Era)
struct SingleParamEventList {
    clap_input_events_t list;
    std::vector<clap_event_param_value_t> events;

    static uint32_t CLAP_ABI size(const struct clap_input_events* l) {
        return static_cast<uint32_t>(static_cast<const SingleParamEventList*>(l->ctx)->events.size());
    }
    static const clap_event_header_t* CLAP_ABI get(const struct clap_input_events* l, uint32_t index) {
        return reinterpret_cast<const clap_event_header_t*>(
            &static_cast<const SingleParamEventList*>(l->ctx)->events[index]);
    }
};

bool CLAP_ABI emptyOutTryPush(const struct clap_output_events*, const clap_event_header_t*) { return false; }
const clap_output_events_t kEmptyOutEvents { nullptr, emptyOutTryPush };

int64_t CLAP_ABI streamRead(const struct clap_istream* stream, void* buffer, uint64_t size) {
    auto* mis = static_cast<juce::MemoryInputStream*>(stream->ctx);
    return mis->read(buffer, static_cast<int>(size));
}
int64_t CLAP_ABI streamWrite(const struct clap_ostream* stream, const void* buffer, uint64_t size) {
    auto* mos = static_cast<juce::MemoryOutputStream*>(stream->ctx);
    return mos->write(buffer, static_cast<size_t>(size)) ? static_cast<int64_t>(size) : -1;
}

const char* getPlatformGuiApi() {
#if JUCE_WINDOWS
    return CLAP_WINDOW_API_WIN32;
#elif JUCE_MAC
    return CLAP_WINDOW_API_COCOA;
#elif JUCE_LINUX
    return CLAP_WINDOW_API_X11;
#else
    return "";
#endif
}
} // namespace

// ======================================================================
// ClapSharedLibrary
// ======================================================================
bool ClapSharedLibrary::load(const juce::File& clapFile) {
    juce::File binaryFile = clapFile;
#if JUCE_MAC
    if (clapFile.isDirectory() && clapFile.getFileExtension() == ".clap") {
        binaryFile = clapFile.getChildFile("Contents/MacOS")
                             .getChildFile(clapFile.getFileNameWithoutExtension());
    }
#endif
    if (!binaryFile.existsAsFile() || !dynLib.open(binaryFile.getFullPathName()))
        return false;

    entry = reinterpret_cast<const clap_plugin_entry_t*>(dynLib.getFunction("clap_entry"));
    if (!entry || !entry->init(clapFile.getFullPathName().toRawUTF8()))
        return false;

    factory = static_cast<const clap_plugin_factory_t*>(entry->get_factory(CLAP_PLUGIN_FACTORY_ID));
    return factory != nullptr;
}

ClapSharedLibrary::~ClapSharedLibrary() {
    if (entry) entry->deinit();
    dynLib.close();
}

// ======================================================================
// ClapStripInstance: audio, params & state
// ======================================================================
ClapStripInstance::ClapStripInstance(const clap_plugin_factory_t* factory, const char* pluginId) {
    hostStruct.clap_version = CLAP_VERSION;
    hostStruct.host_data = this;
    hostStruct.name = "Chameleon Console Rack";
    hostStruct.vendor = "smallbutfine";
    hostStruct.url = "https://github.com" "smallbutfine/ChameleonConsole";
    hostStruct.version = "1.0.0";
    hostStruct.get_extension = hostGetExtension;
    hostStruct.request_restart = hostRequestRestart;
    hostStruct.request_process = hostRequestProcess;
    hostStruct.request_callback = hostRequestCallback;

    if (!factory) return;
    plugin = factory->create_plugin(factory, &hostStruct, pluginId);
    if (!plugin || !plugin->init(plugin)) {
        plugin = nullptr;
        return;
    }
    extParams = static_cast<const clap_plugin_params_t*>(plugin->get_extension(plugin, CLAP_EXT_PARAMS));
    extState  = static_cast<const clap_plugin_state_t*>(plugin->get_extension(plugin, CLAP_EXT_STATE));
    extGui    = static_cast<const clap_plugin_gui_t*>(plugin->get_extension(plugin, CLAP_EXT_GUI));

    // Enumerate the plugin's actual parameter IDs in declared order
    // (index 0 = "Console (era)"). The real CLAP IDs are not 0..N.
    if (extParams && extParams->count && extParams->get_info) {
        const uint32_t n = extParams->count(plugin);
        paramIds.reserve(n);
        for (uint32_t i = 0; i < n; ++i) {
            clap_param_info_t info{};
            if (extParams->get_info(plugin, i, &info))
                paramIds.push_back(info.id);
        }
    }
}

ClapStripInstance::~ClapStripInstance() {
    destroyGui();
    releaseResources();
    if (plugin) plugin->destroy(plugin);
}

void ClapStripInstance::prepareToPlay(double sampleRate, uint32_t maxFrames) {
    if (!plugin) return;
    releaseResources();
    if (plugin->activate(plugin, sampleRate, 1, maxFrames)) {
        isActivated = true;
        plugin->start_processing(plugin);
    }
}

void ClapStripInstance::releaseResources() {
    if (plugin && isActivated) {
        plugin->stop_processing(plugin);
        plugin->deactivate(plugin);
        isActivated = false;
    }
}

void ClapStripInstance::processMono(float* channelData, uint32_t numFrames) {
    if (!plugin || !isActivated) return;
    const juce::ScopedTryLock pl(processLock);
    if (!pl.isLocked()) return; // flush or state I/O in progress; retry next block
    processAudio(channelData, numFrames);
}

void ClapStripInstance::processAudio(float* channelData, uint32_t numFrames) {
    if (!plugin || !isActivated) return;

    SingleParamEventList inEvents;
    inEvents.list.ctx = &inEvents;
    inEvents.list.size = SingleParamEventList::size;
    inEvents.list.get = SingleParamEventList::get;

    {
        const juce::ScopedTryLock sl(paramLock);
        if (sl.isLocked() && !pendingParamEvents.empty()) {
            for (const auto& [id, val] : pendingParamEvents) {
                clap_event_param_value_t ev{};
                ev.header.size = sizeof(ev);
                ev.header.time = 0;
                ev.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
                ev.header.type = CLAP_EVENT_PARAM_VALUE;
                ev.header.flags = 0;
                ev.param_id = id;
                ev.cookie = nullptr;
                ev.note_id = -1;
                ev.port_index = -1;
                ev.channel = -1;
                ev.key = -1;
                ev.value = val;
                inEvents.events.push_back(ev);
            }
            pendingParamEvents.clear();
        }
    }

    float* inPtrs[1]  = { channelData };
    float* outPtrs[1] = { channelData };

    clap_audio_buffer_t inBuf{};
    inBuf.data32 = inPtrs;
    inBuf.channel_count = 1;

    clap_audio_buffer_t outBuf{};
    outBuf.data32 = outPtrs;
    outBuf.channel_count = 1;

    clap_process_t proc{};
    proc.steady_time = -1;
    proc.frames_count = numFrames;
    proc.transport = nullptr;
    proc.audio_inputs = &inBuf;
    proc.audio_outputs = &outBuf;
    proc.audio_inputs_count = 1;
    proc.audio_outputs_count = 1;
    proc.in_events = &inEvents.list;
    proc.out_events = &kEmptyOutEvents;

    plugin->process(plugin, &proc);
}

void ClapStripInstance::setParameter(clap_id paramId, double value) {
    const juce::ScopedLock sl(paramLock);
    pendingParamEvents.emplace_back(paramId, value);
}

double ClapStripInstance::getParameter(clap_id paramId) const {
    if (!plugin || !extParams || !extParams->get_value) return 0.0;
    double val = 0.0;
    extParams->get_value(plugin, paramId, &val);
    return val;
}

void ClapStripInstance::setParameterByIndex(int paramIndex, double value) {
    if (paramIndex < 0 || paramIndex >= static_cast<int>(paramIds.size())) return;
    setParameter(paramIds[static_cast<size_t>(paramIndex)], value);
}

double ClapStripInstance::getParameterByIndex(int paramIndex) const {
    if (paramIndex < 0 || paramIndex >= static_cast<int>(paramIds.size())) return 0.0;
    return getParameter(paramIds[static_cast<size_t>(paramIndex)]);
}

std::array<double, ClapStripInstance::NumParams> ClapStripInstance::getAllParameters() const {
    std::array<double, NumParams> vals{};
    const int n = juce::jmin(NumParams, getNumDeclaredParams());
    for (int i = 0; i < n; ++i) {
        vals[static_cast<size_t>(i)] = getParameterByIndex(i);
    }
    return vals;
}

void ClapStripInstance::pumpGui() {
    if (plugin) plugin->on_main_thread(plugin);
}

void ClapStripInstance::flushParameters(bool pumpGui) {
    if (!plugin || !isActivated) return;
    const juce::ScopedTryLock pl(processLock);
    if (!pl.isLocked()) return; // audio thread is processing this strip; it drains the events itself
    bool hasPending = false;
    {
        const juce::ScopedTryLock sl(paramLock);
        hasPending = sl.isLocked() && !pendingParamEvents.empty();
    }
    if (!hasPending) return;
    // 0-frame process: events are applied, the DSP early-exits on null ports
    processAudio(nullptr, 0);
    if (pumpGui)
        plugin->on_main_thread(plugin); // InvalidateRect -> repaint with new artwork
}

juce::MemoryBlock ClapStripInstance::getState() const {
    juce::MemoryBlock mb;
    if (!plugin || !extState) return mb;
    const juce::ScopedLock pl(processLock); // wait for any in-flight audio block
    juce::MemoryOutputStream mos(mb, false);
    clap_ostream_t stream { &mos, streamWrite };
    extState->save(plugin, &stream);
    return mb;
}

void ClapStripInstance::setState(const void* data, size_t size) {
    if (!plugin || !extState || !data || size == 0) return;
    const juce::ScopedLock pl(processLock); // wait for any in-flight audio block
    juce::MemoryInputStream mis(data, size, false);
    clap_istream_t stream { &mis, streamRead };
    extState->load(plugin, &stream);
}

// ======================================================================
// ClapStripInstance: native GUI
// ======================================================================
bool ClapStripInstance::createGui(void* nativeParentHandle) {
    if (!plugin || !extGui || !nativeParentHandle) return false;
    destroyGui();

    const char* api = getPlatformGuiApi();
    if (!extGui->is_api_supported(plugin, api, false))
        return false;
    if (!extGui->create(plugin, api, false))
        return false;

    clap_window_t win{};
    win.api = api;
#if JUCE_WINDOWS
    win.win32 = nativeParentHandle;
#elif JUCE_MAC
    win.cocoa = nativeParentHandle;
#elif JUCE_LINUX
    win.x11 = reinterpret_cast<clap_xwnd>(nativeParentHandle);
#endif

    if (!extGui->set_parent(plugin, &win)) {
        extGui->destroy(plugin);
        return false;
    }
    guiCreated = true;
    extGui->show(plugin);
    return true;
}

void ClapStripInstance::destroyGui() {
    if (plugin && extGui && guiCreated) {
        extGui->hide(plugin);
        extGui->destroy(plugin);
        guiCreated = false;
    }
}

void ClapStripInstance::setGuiVisible(bool visible) {
    if (plugin && extGui && guiCreated) {
        if (visible) extGui->show(plugin);
        else extGui->hide(plugin);
    }
}

void ClapStripInstance::setGuiSize(uint32_t width, uint32_t height) {
    if (plugin && extGui && guiCreated && extGui->set_size) {
        extGui->set_size(plugin, width, height);
    }
}

// ======================================================================
// Empirical peer pixel scale
// ======================================================================
double getPeerPixelScale(juce::ComponentPeer* peer) {
    if (peer == nullptr) return 1.0;
#if JUCE_WINDOWS
    const auto logical = peer->getComponent().getLocalBounds();
    RECT rc{};
    if (logical.isEmpty()
        || !GetClientRect(static_cast<HWND>(peer->getNativeHandle()), &rc)
        || rc.right == 0 || rc.bottom == 0)
        return 1.0;
    const double sx = rc.right  / static_cast<double>(logical.getWidth());
    const double sy = rc.bottom / static_cast<double>(logical.getHeight());
    return (sx + sy) * 0.5;
#else
    return 1.0;
#endif
}

// ======================================================================
// ClapStripViewComponent: native sub-view wrapper (Win32 / Cocoa / X11)
// ======================================================================
ClapStripViewComponent::ClapStripViewComponent(ClapStripInstance& stripInstance,
                                                int width, int height)
    : juce::ComponentMovementWatcher(this), strip(stripInstance)
{
    setSize(width, height);
    setOpaque(true);
}

ClapStripViewComponent::~ClapStripViewComponent() {
    detachNativeView();
}

void ClapStripViewComponent::parentHierarchyChanged()     { attachNativeView(); }
void ClapStripViewComponent::visibilityChanged()          { attachNativeView(); updateNativeBounds(); }
void ClapStripViewComponent::componentPeerChanged()       { detachNativeView(); }
void ClapStripViewComponent::componentVisibilityChanged() { updateNativeBounds(); }
void ClapStripViewComponent::componentMovedOrResized(bool, bool) { updateNativeBounds(); }

void ClapStripViewComponent::attachNativeView() {
    if (attached) return;
    auto* peer = getPeer();
    if (!peer) return;
    void* parentHandle = peer->getNativeHandle();
    if (!parentHandle) return;

    // Native windows are placed in physical pixels. Convert the strip's
    // logical size using the peer's real pixel scale.
    const double scale = getPeerPixelScale(peer);
    const int physW = juce::roundToInt(getWidth()  * scale);
    const int physH = juce::roundToInt(getHeight() * scale);

#if JUCE_WINDOWS
    HWND parentHwnd = static_cast<HWND>(parentHandle);
    HWND childHwnd = CreateWindowExW(
        0, L"STATIC", L"",
        WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
        0, 0, physW, physH,
        parentHwnd, nullptr, GetModuleHandle(nullptr), nullptr);
    if (childHwnd && strip.createGui(childHwnd)) {
        childNativeView = childHwnd;
        attached = true;
        // ChameleonConsole creates its strip window as a WS_POPUP and merely
        // SetParent()s it, which keeps its old screen-space coordinates.
        // Convert it into a real WS_CHILD and force it to fill the strip
        // container exactly, so painting and hit-testing line up.
        if (HWND pluginWin = GetWindow(childHwnd, GW_CHILD)) {
            const LONG_PTR style = GetWindowLongPtrW(pluginWin, GWL_STYLE);
            SetWindowLongPtrW(pluginWin, GWL_STYLE,
                ((style & ~static_cast<LONG_PTR>(WS_POPUP | WS_CLIPSIBLINGS))
                 | WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN));
            SetWindowPos(pluginWin, nullptr, 0, 0, physW, physH,
                         SWP_FRAMECHANGED | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        updateNativeBounds();
    } else if (childHwnd) {
        DestroyWindow(childHwnd);
    }
#elif JUCE_MAC
    NSView* parentView = (__bridge NSView*)parentHandle;
    NSView* subView = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, physW, physH)];
    [subView setWantsLayer:YES];
    [parentView addSubview:subView];
    if (strip.createGui((__bridge void*)subView)) {
        childNativeView = (__bridge_retained void*)subView;
        attached = true;
        updateNativeBounds();
    } else {
        [subView removeFromSuperview];
    }
#elif JUCE_LINUX
    Display* display = XOpenDisplay(nullptr);
    if (!display) return;
    Window parentWin = reinterpret_cast<Window>(parentHandle);
    Window childWin = XCreateSimpleWindow(
        display, parentWin, 0, 0, physW, physH, 0, 0, 0);
    XMapWindow(display, childWin);
    XFlush(display);
    XCloseDisplay(display);
    if (strip.createGui(reinterpret_cast<void*>(childWin))) {
        childNativeView = reinterpret_cast<void*>(childWin);
        attached = true;
        updateNativeBounds();
    }
#endif
}

void ClapStripViewComponent::updateNativeBounds() {
    if (!attached || !childNativeView) return;
    auto* peer = getPeer();
    if (!peer) return;

    // Position of the strip's top-left, relative to the top-level window (logical px)
    auto posInPeer = peer->getComponent().getLocalPoint(this, juce::Point<int>(0, 0));

    // Clip to the parent Viewport so strips can never paint over the top
    // bar / scrollbars or steal mouse clicks outside the desk area
    juce::Rectangle<int> visible(posInPeer.x, posInPeer.y, getWidth(), getHeight());
    bool clippedEmpty = false;
    if (auto* viewport = findParentComponentOfClass<juce::Viewport>()) {
        auto vpBoundsInPeer = peer->getComponent().getLocalArea(viewport, viewport->getLocalBounds());
        visible = visible.getIntersection(vpBoundsInPeer);
        clippedEmpty = visible.isEmpty();
    }

    if (clippedEmpty) {
        strip.setGuiVisible(false);
#if JUCE_WINDOWS
        ShowWindow(static_cast<HWND>(childNativeView), SW_HIDE);
#elif JUCE_MAC
        [(__bridge NSView*)childNativeView setHidden:YES];
#elif JUCE_LINUX
        if (Display* display = XOpenDisplay(nullptr)) {
            XUnmapWindow(display, reinterpret_cast<Window>(childNativeView));
            XFlush(display);
            XCloseDisplay(display);
        }
#endif
        return;
    }

    strip.setGuiVisible(isShowing());
#if JUCE_WINDOWS
    const double scale = getPeerPixelScale(peer);
    const int physW = juce::roundToInt(getWidth()  * scale);
    const int physH = juce::roundToInt(getHeight() * scale);
    const int winX  = juce::roundToInt(posInPeer.x * scale);
    const int winY  = juce::roundToInt(posInPeer.y * scale);

    HWND hwnd = static_cast<HWND>(childNativeView);
    // Clip region (window-local, physical px) = visible area of the strip
    const int visX = juce::roundToInt(visible.getX() * scale);
    const int visY = juce::roundToInt(visible.getY() * scale);
    const int visW = juce::roundToInt(visible.getWidth()  * scale);
    const int visH = juce::roundToInt(visible.getHeight() * scale);
    if (HRGN rgn = CreateRectRgn(visX - winX, visY - winY,
                                 visX - winX + visW, visY - winY + visH))
        SetWindowRgn(hwnd, rgn, TRUE); // system takes ownership of the region

    ShowWindow(hwnd, isShowing() ? SW_SHOW : SW_HIDE);
    SetWindowPos(hwnd, nullptr, winX, winY, physW, physH,
                 SWP_NOZORDER | SWP_NOACTIVATE);
#elif JUCE_MAC
    NSView* subView = (__bridge NSView*)childNativeView;
    NSView* parentView = [subView superview];
    [subView setHidden:!isShowing()];
    if (parentView) {
        // Flip Y if parent NSView uses bottom-left Cocoa coordinates
        CGFloat yCoord = [parentView isFlipped]
            ? posInPeer.y
            : ([parentView bounds].size.height - posInPeer.y - getHeight());
        [subView setFrame:NSMakeRect(posInPeer.x, yCoord, getWidth(), getHeight())];
    }
#elif JUCE_LINUX
    if (Display* display = XOpenDisplay(nullptr)) {
        Window childWin = reinterpret_cast<Window>(childNativeView);
        if (isShowing()) {
            XMapWindow(display, childWin);
            XMoveResizeWindow(display, childWin, posInPeer.x, posInPeer.y,
                              getWidth(), getHeight());
        } else {
            XUnmapWindow(display, childWin);
        }
        XFlush(display);
        XCloseDisplay(display);
    }
#endif
}

void ClapStripViewComponent::detachNativeView() {
    if (!attached) return;
    strip.destroyGui();
#if JUCE_WINDOWS
    if (childNativeView) {
        DestroyWindow(static_cast<HWND>(childNativeView));
    }
#elif JUCE_MAC
    if (childNativeView) {
        NSView* subView = (__bridge_transfer NSView*)childNativeView;
        [subView removeFromSuperview];
    }
#elif JUCE_LINUX
    if (childNativeView) {
        if (Display* display = XOpenDisplay(nullptr)) {
            XDestroyWindow(display, reinterpret_cast<Window>(childNativeView));
            XFlush(display);
            XCloseDisplay(display);
        }
    }
#endif
    childNativeView = nullptr;
    attached = false;
}
