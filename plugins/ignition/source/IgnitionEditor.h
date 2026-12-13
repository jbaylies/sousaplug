// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// IGNITION editor shell (T-005): a yup::YuiView showing plugins/ignition/ui/ignition.yui (Codex, T-004).
//
//  * `params` model: yup::AudioParameterBindingProvider over the 16 processor parameters, installed
//    with editor parameter listening before the document loads. Every UI edit is a host gesture
//    (beginChangeGesture / setValueNotifyingHost / endChangeGesture); host automation reaches the UI
//    through the provider's AudioParameterAttachments on the editor's 60 Hz parameter dispatch.
//  * `telemetry` model: IgnitionTelemetryModel, drained from the processor's lock-free ring by a 60 Hz
//    timer (independent of visual throttling).
//  * Layout: the document is laid out once at the 960 x 600 design size and scaled uniformly (centered,
//    aspect preserved) to the window, per the suite resize policy.
//  * Resources: embedded with yup_add_yui_resources when the T-004 files are present at configure time
//    (SOUSA_IGNITION_HAS_EMBEDDED_UI), or loaded from the source tree with hot reload when configured
//    with SOUSA_IGNITION_UI_HOT_RELOAD. Otherwise, or when loading fails, a plain fallback faceplate
//    explains why, and the plugin still runs and automates normally.

#pragma once

#include <yup_audio_gui/yup_audio_gui.h>
#include <yup_gui_markup/yup_gui_markup.h>
#include <yup_gui_widgets/yup_gui_widgets.h>

#include "IgnitionProcessor.h"
#include "IgnitionTelemetryModel.h"

class IgnitionEditor final
    : public yup::AudioProcessorEditor
    , private yup::Timer
{
public:
    static constexpr int kDesignWidth = 960;
    static constexpr int kDesignHeight = 600;

    explicit IgnitionEditor (IgnitionProcessor& processorToEdit);
    ~IgnitionEditor() override;

    //==============================================================================
    bool isResizable() const override { return true; }
    yup::Size<int> getPreferredSize() const override { return { kDesignWidth, kDesignHeight }; }
    bool shouldPreserveAspectRatio() const override { return true; }

    //==============================================================================
    void resized() override;
    void paint (yup::Graphics& g) override;

private:
    void timerCallback() override;
    void loadInterface();
    void showFallback (const yup::String& reason);

    IgnitionProcessor& processor;

    // Models first: they must outlive the view and its document (members are destroyed in reverse order).
    yup::AudioParameterBindingProvider params;
    IgnitionTelemetryModel telemetry;

    yup::YuiView view;
    yup::Label fallback;
    bool interfaceLoaded = false;

    YUP_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (IgnitionEditor)
};
