#pragma once
#include "PluginProcessor.h"

// ======================================================================
// Part 1 of 2: StripHeaderBar (Bypass, Mute, Solo per channel strip)
// ======================================================================
class StripHeaderBar : public juce::Component {
public:
    StripHeaderBar(int channelIndex, ClapStripInstance& stripInst, int stripWidth)
        : chIndex(channelIndex), strip(stripInst)
    {
        // Scale the header layout with the strip width so B/M/S still fit
        // when the columns are scaled down on high-DPI displays
        const double f = stripWidth / 90.0;
        lblW = juce::jlimit(12, 20, juce::roundToInt(20.0 * f));
        btnW = juce::jlimit(14, 21, juce::roundToInt(21.0 * f));

        addAndMakeVisible(chLabel);
        chLabel.setText(juce::String(chIndex + 1), juce::dontSendNotification);
        chLabel.setJustificationType(juce::Justification::centredLeft);
        chLabel.setFont(juce::FontOptions(
            juce::jlimit(9.0f, 12.0f, 12.0f * static_cast<float>(f)), juce::Font::bold));
        setupToggle(bypassBtn, "B", juce::Colours::dodgerblue, strip.bypassed);
        setupToggle(muteBtn,   "M", juce::Colours::crimson,    strip.muted);
        setupToggle(soloBtn,   "S", juce::Colours::gold,       strip.soloed);
    }

    void paint(juce::Graphics& g) override {
        g.fillAll(juce::Colour(0xff22252a));
        g.setColour(juce::Colour(0xff111215));
        g.drawRect(getLocalBounds());
    }

    void resized() override {
        auto r = getLocalBounds().reduced(2);
        chLabel.setBounds(r.removeFromLeft(lblW));
        bypassBtn.setBounds(r.removeFromLeft(btnW).reduced(1, 0));
        muteBtn.setBounds(r.removeFromLeft(btnW).reduced(1, 0));
        soloBtn.setBounds(r.removeFromLeft(btnW).reduced(1, 0));
    }

private:
    int lblW = 20, btnW = 21;
    void setupToggle(juce::TextButton& btn, const juce::String& text,
                     juce::Colour activeCol, std::atomic<bool>& targetFlag)
    {
        addAndMakeVisible(btn);
        btn.setButtonText(text);
        btn.setClickingTogglesState(true);
        btn.setToggleState(targetFlag.load(), juce::dontSendNotification);
        btn.setColour(juce::TextButton::buttonOnColourId, activeCol);
        btn.setColour(juce::TextButton::textColourOnId, juce::Colours::black);
        btn.onClick = [&btn, &targetFlag] {
            targetFlag.store(btn.getToggleState(), std::memory_order_relaxed);
        };
    }

    int chIndex;
    ClapStripInstance& strip;
    juce::Label chLabel;
    juce::TextButton bypassBtn, muteBtn, soloBtn;
};

// ======================================================================
// Part 2 of 2: ChameleonRackEditor (master bar, stereo link, banks)
// ======================================================================
class ChameleonRackEditor : public juce::AudioProcessorEditor,
                            private juce::Timer {
public:
    static constexpr int StripHeaderHeight = 24;
    static constexpr int TopBarHeight = 36;

    explicit ChameleonRackEditor(ChameleonRackProcessor& p)
        : AudioProcessorEditor(&p), processor(p)
    {
        // The ChameleonConsole strip artwork is a fixed 90x852 (physical px)
        // native window. Size the strip columns so they are exactly that in
        // physical pixels on high-DPI displays; otherwise the native strip
        // windows no longer line up with the JUCE-drawn rack layout.
        const double scale = juce::Desktop::getInstance().getDisplays()
                                 .getPrimaryDisplay()->scale;
        stripW = juce::jmax(40, juce::roundToInt(90.0  / scale));
        stripH = juce::jmax(100, juce::roundToInt(852.0 / scale));
        // Top master bar: strip count + global era switcher ("lasso")
        addAndMakeVisible(stripCountLabel);
        stripCountLabel.setText("Strips:", juce::dontSendNotification);
        addAndMakeVisible(stripCountBox);
        for (int i = 1; i <= ChameleonRackProcessor::MaxStrips; ++i)
            stripCountBox.addItem(juce::String(i) + " ch", i);
        stripCountBox.setSelectedId(processor.getNumLoadedStrips(), juce::dontSendNotification);
        stripCountBox.onChange = [this] {
            // Destroy the GUI views first so they don't reference freed strips
            stripViews.clear();
            stripHeaders.clear();
            linkButtons.clear();
            processor.loadRackStrips(stripCountBox.getSelectedId());
            rebuildConsoleDesk();
        };

        addAndMakeVisible(eraLabel);
        eraLabel.setText("Master Desk Era:", juce::dontSendNotification);
        addAndMakeVisible(globalEraBox);
        const juce::StringArray eras {
            "Neve 1073", "API 500", "SSL 4000G", "Neve ISA",
            "Mackie VLZ", "EMI REDD", "UA Classic", "Telefunken V72",
            "Helios 69", "Hybrid", "RCA SR-780", "Detroit",
            "Studer 169", "Polar Nordic", "Harrison 32C",
            "Trident A-Range", "MCI JH Series"
        };
        for (int i = 0; i < eras.size(); ++i)
            globalEraBox.addItem(eras[i], i + 1);
        globalEraBox.setSelectedId(1, juce::dontSendNotification);
        globalEraBox.onChange = [this] {
            processor.setGlobalConsoleEra(globalEraBox.getSelectedId() - 1);
        };

        // Bank switcher (1-16 / 17-32)
        addAndMakeVisible(bankLabel);
        bankLabel.setText("Bank:", juce::dontSendNotification);
        setupBankButton(bank1Btn, "1-16", 0);
        setupBankButton(bank2Btn, "17-32", 16);

        // Scrollable locked horizontal desk
        addAndMakeVisible(viewport);
        viewport.setViewedComponent(&deskContainer, false);
        viewport.setScrollBarsShown(false, true);

        rebuildConsoleDesk();
        startTimerHz(30); // 30 Hz polling for smooth stereo link
    }

    ~ChameleonRackEditor() override {
        stopTimer();
        stripViews.clear();
        stripHeaders.clear();
        linkButtons.clear();
    }

    void paint(juce::Graphics& g) override {
        g.fillAll(juce::Colour(0xff18191c));
        g.setColour(juce::Colour(0xff2a2d32));
        g.fillRect(0, 0, getWidth(), TopBarHeight);
        if (!processor.isClapBinaryFound()) {
            g.setColour(juce::Colours::orange);
            g.drawText("ChameleonConsole.clap not found in standard CLAP directories. "
                       "Please install Chameleon Console first.",
                       getLocalBounds().withTrimmedTop(TopBarHeight),
                       juce::Justification::centred);
        }
    }

    void resized() override {
        auto area = getLocalBounds();
        auto header = area.removeFromTop(TopBarHeight).reduced(8, 4);
        stripCountLabel.setBounds(header.removeFromLeft(50));
        stripCountBox.setBounds(header.removeFromLeft(80));
        header.removeFromLeft(16);
        eraLabel.setBounds(header.removeFromLeft(115));
        globalEraBox.setBounds(header.removeFromLeft(160));
        if (processor.getNumLoadedStrips() > 16) {
            header.removeFromLeft(20);
            bankLabel.setBounds(header.removeFromLeft(42));
            bank1Btn.setBounds(header.removeFromLeft(54).reduced(2, 0));
            bank2Btn.setBounds(header.removeFromLeft(58).reduced(2, 0));
        }
        viewport.setBounds(area);
    }

    // Once the editor is on the desktop, verify the strip columns against the
    // peer's REAL pixel scale (the primary display guess may be wrong on
    // multi-monitor setups) and rebuild the desk if the sizes differ.
    void parentHierarchyChanged() override {
        if (auto* peer = getPeer()) {
            const double s = getPeerPixelScale(peer);
            const int w = juce::jmax(40, juce::roundToInt(90.0  / s));
            const int h = juce::jmax(100, juce::roundToInt(852.0 / s));
            if (w != stripW || h != stripH) {
                stripW = w;
                stripH = h;
                rebuildConsoleDesk();
            }
        }
    }

private:
    void setupBankButton(juce::TextButton& btn, const juce::String& label, int startStripIndex) {
        addAndMakeVisible(btn);
        btn.setButtonText(label);
        btn.setRadioGroupId(1001);
        btn.setClickingTogglesState(true);
        btn.setColour(juce::TextButton::buttonOnColourId, juce::Colours::limegreen);
        btn.setColour(juce::TextButton::textColourOnId, juce::Colours::black);
        btn.onClick = [this, startStripIndex] {
            viewport.setViewPosition(startStripIndex * stripW, 0);
        };
    }

    void timerCallback() override {
        processor.syncLinkedPairs();
        // Keep the active bank button in sync with the current scroll position
        if (processor.getNumLoadedStrips() > 16) {
            const int viewX = viewport.getViewPositionX();
            const bool isSecondBank = viewX >= (8 * stripW);
            bank1Btn.setToggleState(!isSecondBank, juce::dontSendNotification);
            bank2Btn.setToggleState(isSecondBank, juce::dontSendNotification);
        }
    }

    void rebuildConsoleDesk() {
        stripViews.clear();
        stripHeaders.clear();
        linkButtons.clear();

        const int count = processor.getNumLoadedStrips();
        for (int i = 0; i < count; ++i) {
            if (auto* strip = processor.getStrip(i)) {
                const int xPos = i * stripW;

                // Channel header (channel number + B / M / S)
                auto hdr = std::make_unique<StripHeaderBar>(i, *strip, stripW);
                deskContainer.addAndMakeVisible(hdr.get());
                hdr->setBounds(xPos, 0, stripW, StripHeaderHeight);
                stripHeaders.push_back(std::move(hdr));

                // Native CLAP channel strip below
                auto view = std::make_unique<ClapStripViewComponent>(*strip, stripW, stripH);
                deskContainer.addAndMakeVisible(view.get());
                view->setBounds(xPos, StripHeaderHeight, stripW, stripH);
                stripViews.push_back(std::move(view));
            }
        }

        // Stereo-link buttons on pair boundaries (1|2, 3|4, 5|6 ...)
        const int numPairs = count / 2;
        for (int pair = 0; pair < numPairs; ++pair) {
            auto lnk = std::make_unique<juce::TextButton>("LNK");
            lnk->setClickingTogglesState(true);
            lnk->setToggleState(processor.isPairLinked(pair), juce::dontSendNotification);
            lnk->setColour(juce::TextButton::buttonOnColourId, juce::Colours::orange);
            lnk->setColour(juce::TextButton::textColourOnId, juce::Colours::black);
            lnk->onClick = [this, pair, btn = lnk.get()] {
                processor.setPairLinked(pair, btn->getToggleState());
            };
            deskContainer.addAndMakeVisible(lnk.get());
            const int boundaryX = (pair * 2 + 1) * stripW;
            lnk->setBounds(boundaryX - 15, 2, 30, StripHeaderHeight - 4);
            lnk->toFront(false);
            linkButtons.push_back(std::move(lnk));
        }

        const bool showBanks = count > 16;
        bankLabel.setVisible(showBanks);
        bank1Btn.setVisible(showBanks);
        bank2Btn.setVisible(showBanks);
        bank1Btn.setToggleState(true, juce::dontSendNotification);

        const int totalDeskWidth = juce::jmax(580, count * stripW);
        const int totalDeskHeight = StripHeaderHeight + stripH;
        deskContainer.setSize(totalDeskWidth, totalDeskHeight);

        // Keep the window fully on the screen; scroll the desk vertically
        // when the 852 px strips are taller than the display work area
        auto userArea = juce::Desktop::getInstance().getDisplays()
                           .getPrimaryDisplay()->userArea;
        const int maxWindowWidth  = juce::jmax(400, userArea.getWidth()  - 16);
        const int maxWindowHeight = juce::jmax(300, userArea.getHeight() - 40); // title bar + margin

        const int visibleWidth = juce::jmin(totalDeskWidth, 1440, maxWindowWidth);
        const bool needHScroll = totalDeskWidth > visibleWidth;
        const int hScrollHeight = needHScroll ? 14 : 0;
        int windowHeight = totalDeskHeight + TopBarHeight + hScrollHeight;
        const bool needVScroll = windowHeight > maxWindowHeight;
        if (needVScroll)
            windowHeight = maxWindowHeight;

        viewport.setScrollBarsShown(needVScroll, needHScroll);
        setSize(visibleWidth, windowHeight);
        resized();
    }

    ChameleonRackProcessor& processor;
    int stripW = 90, stripH = 852; // logical strip size (= 90x852 physical px)
    juce::Label stripCountLabel, eraLabel, bankLabel;
    juce::ComboBox stripCountBox, globalEraBox;
    juce::TextButton bank1Btn, bank2Btn;
    juce::Viewport viewport;
    juce::Component deskContainer;
    std::vector<std::unique_ptr<StripHeaderBar>> stripHeaders;
    std::vector<std::unique_ptr<ClapStripViewComponent>> stripViews;
    std::vector<std::unique_ptr<juce::TextButton>> linkButtons;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ChameleonRackEditor)
};
