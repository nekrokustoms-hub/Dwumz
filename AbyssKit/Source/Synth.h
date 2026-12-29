#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include <cmath>

// Renders one synthesized hit. layer = velocity layer (0..2), rr = round robin (0..3).
// Edit the numbers here to reshape the kit.
inline juce::AudioBuffer<float> renderDrum (int pad, int layer, int rr, double sr)
{
    const float lengths[] = { 0.6f, 0.8f, 0.2f, 1.2f, 1.2f, 1.8f, 2.0f, 4.0f, 4.0f };
    juce::AudioBuffer<float> b (1, (int) (lengths[pad] * sr));
    juce::Random r (1000 + pad * 100 + layer * 10 + rr);
    const float hard = 0.45f + 0.275f * layer;           // brightness / attack
    const float jit = 1.0f + (r.nextFloat() - 0.5f) * 0.025f;
    const double tau = juce::MathConstants<double>::twoPi;
    double p1 = 0, p2 = 0, metal[6] = {};
    float last = 0, hp = 0;
    auto* d = b.getWritePointer (0);

    for (int i = 0; i < b.getNumSamples(); ++i)
    {
        const float t = (float) (i / sr);
        auto env = [t, jit] (float decay) { return std::exp (-t / (decay * jit)); };
        auto osc = [&] (double& p, float f) { p += tau * f * jit / sr; return (float) std::sin (p); };
        const float n = r.nextFloat() * 2.0f - 1.0f;
        hp = 0.7f * (hp + n - last); last = n;           // high-passed noise

        auto cymbal = [&] (float base)
        {
            const float ratio[] = { 1.0f, 1.483f, 1.932f, 2.546f, 2.630f, 3.897f };
            float s = 0;
            for (int k = 0; k < 6; ++k) s += osc (metal[k], base * ratio[k]) > 0 ? 1.0f : -1.0f;
            return s / 6.0f;
        };

        float s = 0;
        switch (pad)
        {
            case 0: s = std::tanh (2.2f * osc (p1, 47 + 160 * env (0.016f)) * env (0.13f))
                      + hard * (0.7f * hp * env (0.003f) + 0.5f * osc (p2, 3600) * env (0.004f)); break;
            case 1: s = std::tanh (1.8f * (0.7f * osc (p1, 205 + 90 * env (0.01f)) * env (0.07f)
                        + 0.35f * osc (p2, 335) * env (0.05f) + hard * hp * env (0.16f))); break;
            case 2: s = (0.6f * cymbal (540) + hard * hp) * env (0.035f) * 0.6f; break;
            case 3: s = (0.6f * cymbal (540) + hard * hp) * env (0.32f) * 0.5f; break;
            case 4: case 5:
            {
                const float f = pad == 4 ? 140.0f : 78.0f;
                s = std::tanh (1.7f * osc (p1, f * (1.0f + 0.6f * env (0.04f))) * env (pad == 4 ? 0.3f : 0.45f))
                    + 0.3f * hard * hp * env (0.015f);
                break;
            }
            case 6: s = std::tanh (3.0f * (cymbal (310) + hard * hp) * env (0.5f)) * 0.5f; break;
            case 7: s = (0.5f * cymbal (420) + hard * hp) * env (1.1f) * 0.45f; break;
            default: s = std::tanh (2.0f * osc (p1, 30 + 65 * env (0.6f)) * env (1.3f)); break;
        }
        const float fadeOut = juce::jmin (1.0f, (b.getNumSamples() - i) / (float) (0.02 * sr));
        d[i] = 0.8f * s * fadeOut;
    }
    return b;
}
