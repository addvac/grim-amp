#pragma once

#include "UI/ModuleUi.h"

namespace grim
{
class Module;

/**
    The picture at the top of every generator and effect window: it shows what
    the module does with its current (modulated) settings and can be edited by
    dragging its handles, like the displays in Serum and Vital.

    Pictures come from the real DSP wherever the module allows it: a private
    "probe" instance of the module, owned by this component and never seen by
    the audio thread, renders a waveform or an impulse response with the
    current values. Static curves (distortion, compressor, OTT) use the same
    functions the DSP uses.

      Oscillators      one rendered cycle (wavetable: plus the 3D frame stack)
      Granulator       sample overview, play position, spray, grain window
      Noise / Foley    half a second of output with its decay
      Filter, formant,
      comb, EQ         frequency response (impulse through the probe + FFT)
      Multiband        the three Linkwitz-Riley bands
      Convolver        pre-delay and the low/high-cut band
      Distortion       transfer curve over a sine
      Compressor, OTT  static level curves
      Delay, reverb    left/right echo envelope over time
      Utility          stereo image and channel gains

    Handles: drag to set the two parameters named on the handle (x, y);
    shift for fine; double-click to reset them.
*/
class ModuleVisual final : public juce::Component,
                           private juce::Timer
{
public:
    ModuleVisual (UiContext& context, juce::ValueTree moduleNode, const ModuleTypeInfo& typeInfo);
    ~ModuleVisual() override;

    static bool supports (const ModuleTypeInfo& typeInfo) noexcept;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    enum class View { waveform, wavetable, granular, noise, response, crossover, convolver,
                      distortion, compressor, ott, echoes, stereo };

    struct Handle
    {
        int x = -1, y = -1;             // parameter indices, -1 = fixed position
        float fixedX = 0.5f, fixedY = 0.5f;
    };

    void timerCallback() override;
    bool pullValues();
    void recompute();
    void ensureProbe (double sampleRate);

    int indexOf (const char* paramId) const noexcept;
    float value (const char* paramId) const noexcept;        // live (modulated) plain value
    bool isFrequency (int param) const noexcept;
    float toNorm (int param, float plain) const noexcept;
    float fromNorm (int param, float norm) const noexcept;
    juce::Rectangle<float> plotArea() const noexcept;
    juce::Point<float> handlePosition (const Handle&, bool live) const noexcept;
    int handleAt (juce::Point<float>) const noexcept;
    void setParam (int param, float plain);
    juce::String describe (int param, float plain) const;

    // Renderers for the different views.
    void computeGenerator();
    void computeResponse();
    void computeEchoes();
    std::vector<float> responseFromImpulse (const std::vector<float>& impulse, double sampleRate, int width) const;
    std::vector<float> runEffectImpulse (double sampleRate, int length, int channel);

    UiContext& ctx;
    juce::ValueTree module;
    const ModuleTypeInfo& type;
    juce::String typeId;
    View view = View::waveform;

    std::vector<juce::ValueTree> paramNodes;
    std::vector<float> live, base;
    std::vector<Handle> handles;
    int activeHandle = -1, hoverHandle = -1;
    juce::Point<float> dragStart;
    float dragStartX = 0.0f, dragStartY = 0.0f;
    bool dirty = true;

    std::unique_ptr<Module> probe;
    double probeRate = 0.0;
    juce::String probeResource;

    std::vector<float> curveA, curveB, curveC;            // per-pixel results
    std::vector<std::vector<float>> frames;               // wavetable stack
    std::vector<std::pair<float, float>> overview;        // sample min/max per pixel
    float sampleSeconds = 0.0f, windowSeconds = 1.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ModuleVisual)
};
} // namespace grim
