#pragma once
#include "PluginProcessor.h"

// ======================================================================
// Part 1 of 2: StripHeaderBar (Bypass, Mute, Solo per channel strip)
// ======================================================================
class StripHeaderBar : public juce::Component {
public:
    StripHeaderBar(int channelIndex, ClapStripInstance& stripInst)
        : chIndex(channelIndex), strip(stripInst)
    {
        addAndMakeVisible(chLabel);
        chLabel.setText(juce::String(chIndex + 1), juce::dontSendNotification);
        chLabel.setJustificationType(juce::Justification::centredLeft);
        chLabel.setFont(juce::FontOptions(12.0f, juce::Font::bold));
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
        chLabel.setBounds(r.removeFromLeft(20));
        const int btnW = 21;
        bypassBtn.setBounds(r.removeFromLeft(btnW).reduced(1, 0));
        muteBtn.setBounds(r.removeFromLeft(btnW).reduced(1, 0));
        soloBtn.setBounds(r.removeFromLeft(btnW).reduced(1, 0));
    }

private:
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
    static constexpr int StripWidth = 90;
    static constexpr int StripHeight = 852;
    static constexpr int StripHeaderHeight = 24;
    static constexpr int TopBarHeight = 36;

    explicit ChameleonRackEditor(ChameleonRackProcessor& p)
        : AudioProcessorEditor(&p), processor(p)
    {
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

private:
    void setupBankButton(juce::TextButton& btn, const juce::String& label, int startStripIndex) {
        addAndMakeVisible(btn);
        btn.setButtonText(label);
        btn.setRadioGroupId(1001);
        btn.setClickingTogglesState(true);
        btn.setColour(juce::TextButton::buttonOnColourId, juce::Colours::limegreen);
        btn.setColour(juce::TextButton::textColourOnId, juce::Colours::black);
        btn.onClick = [this, startStripIndex] {
            viewport.setViewPosition(startStripIndex * StripWidth, 0);
        };
    }

    void timerCallback() override {
        processor.syncLinkedPairs();
        // Keep the active bank button in sync with the current scroll position
        if (processor.getNumLoadedStrips() > 16) {
            const int viewX = viewport.getViewPositionX();
            const bool isSecondBank = viewX >= (8 * StripWidth);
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
                const int xPos = i * StripWidth;

                // Channel header (channel number + B / M / S)
                auto hdr = std::make_unique<StripHeaderBar>(i, *strip);
                deskContainer.addAndMakeVisible(hdr.get());
                hdr->setBounds(xPos, 0, StripWidth, StripHeaderHeight);
                stripHeaders.push_back(std::move(hdr));

                // Native CLAP channel strip below
                auto view = std::make_unique<ClapStripViewComponent>(*strip);
                deskContainer.addAndMakeVisible(view.get());
                view->setBounds(xPos, StripHeaderHeight, StripWidth, StripHeight);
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
            const int boundaryX = (pair * 2 + 1) * StripWidth;
            lnk->setBounds(boundaryX - 15, 2, 30, StripHeaderHeight - 4);
            lnk->toFront(false);
            linkButtons.push_back(std::move(lnk));
        }

        const bool showBanks = count > 16;
        bankLabel.setVisible(showBanks);
        bank1Btn.setVisible(showBanks);
        bank2Btn.setVisible(showBanks);
        bank1Btn.setToggleState(true, juce::dontSendNotification);

        const int totalDeskWidth = juce::jmax(580, count * StripWidth);
        const int totalDeskHeight = StripHeaderHeight + StripHeight;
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
