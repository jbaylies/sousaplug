// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// PHANTOM TRANSIENT editor shell (T-009): a yup::YuiView showing plugins/phantom_transient/ui/phantom.yui
// (Codex: spec T-008, implementation T-010). Same structure as IgnitionEditor:
//
//  * `params` model: yup::AudioParameterBindingProvider over the 6 processor parameters (every parameter is a
//    number, including bypass 0/1), installed with editor parameter listening before the document loads. UI
//    edits are host gestures; host automation reaches the UI on the editor's 60 Hz parameter dispatch.
//  * `telemetry` model: PhantomTelemetryModel, drained from the processor's lock-free ring by a 60 Hz timer;
//    KernelResponse curves are re-read from the processor whenever the frames' kernelGeneration changes.
//  * Layout: the document is laid out once at the design size and scaled uniformly (centred, aspect kept).
//  * Resources: embedded with yup_add_yui_resources when the UI files are present at configure time
//    (SOUSA_PHANTOM_HAS_EMBEDDED_UI), or loaded from the source tree with hot reload
//    (SOUSA_PHANTOM_UI_HOT_RELOAD). Otherwise, or when loading fails, a plain fallback faceplate explains why;
//    the plugin still runs and automates normally.

#pragma once

#include <yup_audio_gui/yup_audio_gui.h>
#include <yup_gui_markup/yup_gui_markup.h>
#include <yup_gui_widgets/yup_gui_widgets.h>

#include "PhantomTelemetryModel.h"
#include "PhantomTransientProcessor.h"

class PhantomTransientEditor final
    : public yup::AudioProcessorEditor
    , private yup::Timer
{
public:
    // Suite proportions; T-008 (docs/PHANTOM_TRANSIENT_UI_SPEC.md) fixes the final size — change both here.
    static constexpr int kDesignWidth = 960;
    static constexpr int kDesignHeight = 600;

    explicit PhantomTransientEditor (PhantomTransientProcessor& processorToEdit);
    ~PhantomTransientEditor() override;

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

    PhantomTransientProcessor& processor;

    // Models first: they must outlive the view and its document (members are destroyed in reverse order).
    yup::AudioParameterBindingProvider params;
    PhantomTelemetryModel telemetry;
    PhantomTelemetryModel::FetchResponse fetchResponse;

    yup::YuiView view;
    yup::Label fallback;
    bool interfaceLoaded = false;

    YUP_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PhantomTransientEditor)
};
