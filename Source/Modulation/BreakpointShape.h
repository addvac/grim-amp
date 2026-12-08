#pragma once

#include <juce_data_structures/juce_data_structures.h>
#include <array>
#include <vector>

namespace grim
{
/** One node of a drawable modulation curve. `curve` bends the segment that
    *leaves* this point: 0 = straight, > 0 = slow start / fast end, < 0 = the
    opposite. */
struct Breakpoint
{
    float x = 0.0f;       // 0..1 position within the cycle
    float y = 0.0f;       // 0..1 output value
    float curve = 0.0f;   // -1..1

    bool operator== (const Breakpoint&) const = default;
};

/**
    Multi-breakpoint curve maths for LFOs and envelope-mode LFOs.

    The editable point list lives on the message thread (and in the ValueTree).
    The audio thread never walks the list: it reads a fixed-size lookup table
    rendered from it and handed over through a TripleBuffer.
*/
class BreakpointShape
{
public:
    static constexpr int tableSize = 2048;
    using Table = std::array<float, (size_t) tableSize + 1>;   // +1 guard point for interpolation

    static constexpr float curveSteepness = 10.0f;

    /** Bent interpolation between 0 and 1. */
    static float bend (float t, float curve) noexcept;

    /** Sorts, clamps and closes a point list so it always spans x = 0 .. 1. */
    static void sanitise (std::vector<Breakpoint>& points);

    /** Exact curve value at x (message thread; also used by tests and the UI). */
    static float evaluate (const std::vector<Breakpoint>& sanitisedPoints, float x) noexcept;

    /** Renders the lookup table. Allocation-free once `points` exists. */
    static void render (const std::vector<Breakpoint>& sanitisedPoints, Table& table) noexcept;

    /** Linear-interpolated table read; phase is wrapped into [0, 1). */
    static float lookup (const Table& table, double phase) noexcept;

    /** Grid snapping for the editor: divisions <= 0 means "no grid". */
    static float snap (float value, int divisions) noexcept;

    static std::vector<Breakpoint> fromValueTree (const juce::ValueTree& shapeNode);
    static void writeToValueTree (const std::vector<Breakpoint>& points, juce::ValueTree& shapeNode,
                                  juce::UndoManager* undo);

    static std::vector<Breakpoint> makeDefault();   // classic falling ramp, the riddim wobble starting point
};
} // namespace grim
