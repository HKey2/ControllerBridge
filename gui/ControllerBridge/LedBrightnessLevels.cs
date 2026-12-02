namespace ControllerBridge;

// Stable IDs, independent of UI order. High retains the former ON value.
internal static class LedBrightnessLevels
{
    internal const uint Off = 0, High = 1, Medium = 2, Low = 3;
    internal sealed record Choice(uint Id, string Label)
    {
        public override string ToString() => Label;
    }
    internal static bool IsSupported(uint id) => id is Off or Low or Medium or High;
    internal static Choice[] Choices =>
    [
        new(Off, "OFF"),
        new(Low, L.T("輝度 弱", "Low")),
        new(Medium, L.T("輝度 中", "Medium")),
        new(High, L.T("輝度 高", "High"))
    ];
}
