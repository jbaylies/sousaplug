// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// ECOSYSTEM GLASS editor shell (T-023): a yup::YuiView showing plugins/ecosystem_glass/ui/ecosystem.yui (Codex
// Windows builds the faceplate). Same structure as VortexSheetEditor / VelvetTorusEditor:
//
//  * `params` model: yup::AudioParameterBindingProvider over the 15 processor parameters (every parameter is a
//    number, including bypass 0/1), installed with editor parameter listening before the document loads. UI edits
//    are host gestures; host automation reaches the UI on the editor's 60 Hz parameter dispatch.
//  * `telemetry` model: EcosystemTelemetryModel, drained from the processor's lock-free ring by a 60 Hz timer.
//  * Layout: the document is laid out once at the design size and scaled uniformly (centred, aspect kept).
//  * Resources: embedded with yup_add_yui_resources when the UI files are present at configure time
//    (SOUSA_ECOSYSTEM_HAS_EMBEDDED_UI), or loaded from the source tree with hot reload
//    (SOUSA_ECOSYSTEM_UI_HOT_RELOAD). Otherwise, or when loading fails, a plain fallback faceplate explains why; the
//    plugin still runs and automates.

#pragma once

#include <yup_audio_gui/yup_audio_gui.h>
#include <yup_gui_markup/yup_gui_markup.h>
#include <yup_gui_widgets/yup_gui_widgets.h>

#include "EcosystemGlassProcessor.h"
#include "EcosystemTelemetryModel.h"

class EcosystemGlassEditor final
    : public yup::AudioProcessorEditor
    , private yup::Timer
{
public:
    // Suite proportions (same as the other plugins); the UI spec may change both.
    static constexpr int kDesignWidth = 960;
    static constexpr int kDesignHeight = 600;

    explicit EcosystemGlassEditor (EcosystemGlassProcessor& processorToEdit);
    ~EcosystemGlassEditor() override;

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

    EcosystemGlassProcessor& processor;

    // Models first: they must outlive the view and its document (members are destroyed in reverse order).
    yup::AudioParameterBindingProvider params;
    EcosystemTelemetryModel telemetry;

    yup::YuiView view;
    yup::Label fallback;
    bool interfaceLoaded = false;

    YUP_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EcosystemGlassEditor)
};
