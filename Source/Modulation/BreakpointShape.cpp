#include "Modulation/BreakpointShape.h"
#include "Core/Ids.h"
#include <algorithm>
#include <cmath>

namespace grim
{
float BreakpointShape::bend (float t, float curve) noexcept
{
    t = juce::jlimit (0.0f, 1.0f, t);
    const auto k = juce::jlimit (-1.0f, 1.0f, curve) * curveSteepness;

    if (std::abs (k) < 1.0e-4f)
        return t;

    // Normalised exponential: f(0) = 0, f(1) = 1, monotonic for any k.
    return std::expm1 (k * t) / std::expm1 (k);
}

void BreakpointShape::sanitise (std::vector<Breakpoint>& points)
{
    if (points.empty())
    {
        points = makeDefault();
        return;
    }

    for (auto& p : points)
    {
        p.x = juce::jlimit (0.0f, 1.0f, std::isfinite (p.x) ? p.x : 0.0f);
        p.y = juce::jlimit (0.0f, 1.0f, std::isfinite (p.y) ? p.y : 0.0f);
        p.curve = juce::jlimit (-1.0f, 1.0f, std::isfinite (p.curve) ? p.curve : 0.0f);
    }

    // Stable: two points sharing an x form a vertical step in drawn order.
    std::stable_sort (points.begin(), points.end(), [] (const auto& a, const auto& b) { return a.x < b.x; });

    if (points.front().x > 0.0f)
        points.insert (points.begin(), Breakpoint { 0.0f, points.front().y, 0.0f });

    if (points.back().x < 1.0f)
        points.push_back (Breakpoint { 1.0f, points.back().y, 0.0f });
}

float BreakpointShape::evaluate (const std::vector<Breakpoint>& points, float x) noexcept
{
    if (points.empty())
        return 0.0f;

    x = juce::jlimit (0.0f, 1.0f, x);

    // Last segment whose start is <= x, so vertical steps take the later point.
    size_t segment = 0;
    for (size_t i = 0; i + 1 < points.size(); ++i)
        if (points[i].x <= x)
            segment = i;

    if (segment + 1 >= points.size())
        return points.back().y;

    const auto& a = points[segment];
    const auto& b = points[segment + 1];
    const auto width = b.x - a.x;

    if (width <= 1.0e-6f)
        return b.y;

    const auto t = (x - a.x) / width;
    return a.y + (b.y - a.y) * bend (t, a.curve);
}

void BreakpointShape::render (const std::vector<Breakpoint>& points, Table& table) noexcept
{
    if (points.empty())
    {
        table.fill (0.0f);
        return;
    }

    // Single sweep: the segment index only moves forward with x.
    size_t segment = 0;

    for (int i = 0; i <= tableSize; ++i)
    {
        const auto x = (float) i / (float) tableSize;

        while (segment + 2 < points.size() && points[segment + 1].x <= x)
            ++segment;

        const auto& a = points[segment];
        const auto& b = points[juce::jmin (segment + 1, points.size() - 1)];
        const auto width = b.x - a.x;

        table[(size_t) i] = width <= 1.0e-6f ? b.y
                                             : a.y + (b.y - a.y) * bend ((x - a.x) / width, a.curve);
    }
}

float BreakpointShape::lookup (const Table& table, double phase) noexcept
{
    phase -= std::floor (phase);
    const auto position = phase * (double) tableSize;
    const auto index = juce::jmin ((int) position, tableSize - 1);
    const auto frac = (float) (position - (double) index);
    const auto a = table[(size_t) index];
    const auto b = table[(size_t) index + 1];
    return a + (b - a) * frac;
}

float BreakpointShape::snap (float value, int divisions) noexcept
{
    if (divisions <= 0)
        return value;

    return std::round (value * (float) divisions) / (float) divisions;
}

std::vector<Breakpoint> BreakpointShape::fromValueTree (const juce::ValueTree& shapeNode)
{
    std::vector<Breakpoint> points;
    points.reserve ((size_t) shapeNode.getNumChildren());

    for (const auto& child : shapeNode)
        if (child.hasType (ids::POINT))
            points.push_back ({ (float) child.getProperty (ids::x, 0.0f),
                                (float) child.getProperty (ids::y, 0.0f),
                                (float) child.getProperty (ids::curve, 0.0f) });

    sanitise (points);
    return points;
}

void BreakpointShape::writeToValueTree (const std::vector<Breakpoint>& points, juce::ValueTree& shapeNode,
                                        juce::UndoManager* undo)
{
    shapeNode.removeAllChildren (undo);

    for (const auto& p : points)
    {
        juce::ValueTree point { ids::POINT };
        point.setProperty (ids::x, p.x, nullptr)
             .setProperty (ids::y, p.y, nullptr)
             .setProperty (ids::curve, p.curve, nullptr);
        shapeNode.appendChild (point, undo);
    }
}

std::vector<Breakpoint> BreakpointShape::makeDefault()
{
    return { { 0.0f, 1.0f, 0.35f }, { 1.0f, 0.0f, 0.0f } };
}
} // namespace grim
